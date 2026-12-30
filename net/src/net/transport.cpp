#include "net/transport.hpp"

#include <chrono>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <enet/enet.h>

#include "core/strings.hpp"

namespace {
    constexpr auto keep_alive_step = std::chrono::milliseconds(50);
    constexpr auto stalled_after = std::chrono::milliseconds(250);
}

// plain addresses skip the name lookup because that needs internet on some systems
static void set_host(ENetAddress& address, const std::string& host)
{
    if (enet_address_set_host_ip(&address, host.c_str()) != 0)
        enet_address_set_host(&address, host.c_str());
}

net::NetworkTransport::NetworkTransport() {
    enet_initialize();
}

net::NetworkTransport::~NetworkTransport() {
    {
        const std::lock_guard lock(mutex);
        stopping = true;
    }
    wake.notify_all();
    if (keeper.joinable())
        keeper.join();
    shutdown();
    enet_host_destroy(client);
    enet_deinitialize();
}

void net::NetworkTransport::start(u16 port, size_t maxPeers, const std::string& host) {
    const std::lock_guard lock(mutex);

    ENetAddress _address;
    _address.host = ENET_HOST_ANY;
    if (!host.empty())
        set_host(_address, host);
    _address.port = port;

    client = enet_host_create (&_address, maxPeers, 3, 0, 0 );

    if (client == nullptr)
    {
        throw std::runtime_error("An error occurred while trying to create an ENet client host.");
    }

    _state = Connected;
    start_keeper();
}

void net::NetworkTransport::connect(const std::string& address) {
    const std::lock_guard lock(mutex);

    shutdown();

    client = enet_host_create (nullptr, 1, 3, 0, 0 );

    if (client == nullptr)
    {
        throw std::runtime_error("An error occurred while trying to create an ENet client host.");
    }

    std::vector<std::string> address_split = util::split(address,':');

    ENetAddress _address;
    set_host(_address, address_split[0]);
    _address.port = std::stoi(address_split[1]);

    peer = enet_host_connect(client, &_address, 3, 0);
    if (peer == nullptr) {
        throw std::runtime_error("No available peers for initiating connection.");
    }

    _state = Connecting;
    start_keeper();

}

void net::NetworkTransport::shutdown()
{
    const std::lock_guard lock(mutex);
    held.clear();
    if (!client)
        return;

    for (auto& [id, p] : peers)
        enet_peer_disconnect(p, 0);

    ENetEvent event;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(250);
    while (!peers.empty() && std::chrono::steady_clock::now() < deadline)
    {
        if (enet_host_service(client, &event, 10) <= 0)
            continue;
        if (event.type == ENET_EVENT_TYPE_RECEIVE)
            enet_packet_destroy(event.packet);
        else if (event.type == ENET_EVENT_TYPE_DISCONNECT)
            peers.erase(PeerId(reinterpret_cast<uintptr_t>(event.peer->data)));
    }

    for (auto& [id, p] : peers)
        enet_peer_reset(p);
    peers.clear();
    peer = nullptr;

    enet_host_destroy(client);
    client = nullptr;
    _state = Disconnected;
}


void net::NetworkTransport::start_keeper() {
    polledAt = std::chrono::steady_clock::now();
    if (!keeper.joinable())
        keeper = std::thread(&NetworkTransport::keep_alive, this);
}

void net::NetworkTransport::keep_alive() {
    std::unique_lock lock(mutex);
    while (!stopping)
    {
        wake.wait_for(lock, keep_alive_step);
        if (!stopping && std::chrono::steady_clock::now() - polledAt > stalled_after)
            service(held, 0);
    }
}

void net::NetworkTransport::poll(std::vector<Event> &out, u32 timeoutMs) {
    const std::lock_guard lock(mutex);
    out.insert(out.end(), std::make_move_iterator(held.begin()), std::make_move_iterator(held.end()));
    held.clear();
    service(out, timeoutMs);
    polledAt = std::chrono::steady_clock::now();
}

void net::NetworkTransport::service(std::vector<Event> &out, u32 timeoutMs) {
    if (client == nullptr)
        return;
    ENetEvent event;
    u32 wait = timeoutMs;
    while (enet_host_service(client, &event, wait) > 0)
    {
        wait = 0;
        switch (event.type) {
            case ENET_EVENT_TYPE_CONNECT:
            {
                _state = Connected;
                const PeerId id = nextPeerId++;
                event.peer->data = reinterpret_cast<void*>(uintptr_t(id));
                peers[id] = event.peer;
                out.push_back({EventType::Connected, id});
                enet_peer_timeout(event.peer, 0, 2000, 5000);
                break;
            }
            case ENET_EVENT_TYPE_RECEIVE:
            {
                const PeerId id = PeerId(reinterpret_cast<uintptr_t>(event.peer->data));
                Event e{EventType::Received, id, event.channelID};
                e.data.assign(event.packet->data, event.packet->data + event.packet->dataLength);
                enet_packet_destroy(event.packet);
                out.push_back(std::move(e));
                break;
            }
            case ENET_EVENT_TYPE_DISCONNECT:
            {
                const PeerId id = PeerId(reinterpret_cast<uintptr_t>(event.peer->data));
                peers.erase(id);
                event.peer->data = nullptr;
                out.push_back({EventType::Disconnected, id});

                if (peers.empty())
                    _state = Disconnected;
                break;
            }
        }
    }
}

void net::NetworkTransport::flush() {
    const std::lock_guard lock(mutex);
    if (client)
        enet_host_flush(client);
}

void net::NetworkTransport::send(PeerId peer, u8 channel, std::span<const u8> data, bool reliable) {
    const std::lock_guard lock(mutex);
    const auto it = peers.find(peer);
    if (it == peers.end())
        return;
    ENetPacket* packet = enet_packet_create(
     data.data(),
     data.size(),
     reliable ? ENET_PACKET_FLAG_RELIABLE : 0
    );
    if (enet_peer_send(it->second, channel, packet) < 0)
        enet_packet_destroy(packet);
}

void net::NetworkTransport::broadcast(u8 channel, std::span<const u8> data, PeerId except, bool reliable) {
    const std::lock_guard lock(mutex);
    for (auto& [peerId, enetPeer] : peers) {

        if (peerId == except) {
            continue;
        }

        send(peerId,channel,data,reliable);
    }
}

net::Traffic net::NetworkTransport::traffic()
{
    const std::lock_guard lock(mutex);
    if (!client)
        return counted;

    // these are only 32 bits so empty them before they run over
    counted.sentBytes += std::exchange(client->totalSentData, 0);
    counted.sentPackets += std::exchange(client->totalSentPackets, 0);
    counted.receivedBytes += std::exchange(client->totalReceivedData, 0);
    counted.receivedPackets += std::exchange(client->totalReceivedPackets, 0);
    return counted;
}

net::PeerStats net::NetworkTransport::stats()
{
    const std::lock_guard lock(mutex);
    if (!client)
        return measured = {};
    const auto now = std::chrono::steady_clock::now();
    const float seconds = std::chrono::duration<float>(now - measuredAt).count();
    if (seconds < 1.0f)
        return measured;
    const bool first = measuredAt == std::chrono::steady_clock::time_point{};
    measuredAt = now;
    const Traffic total = traffic();
    const Traffic before = std::exchange(countedBefore, total);
    measured.sentBytesPerSecond = first ? 0 : u32(float(total.sentBytes - before.sentBytes) / seconds);
    measured.receivedBytesPerSecond = first ? 0 : u32(float(total.receivedBytes - before.receivedBytes) / seconds);
    if (!peers.empty())
    {
        const ENetPeer& remote = *peers.begin()->second;
        measured.pingMs = remote.roundTripTime;
        measured.jitterMs = remote.roundTripTimeVariance;
        measured.packetLoss = float(remote.packetLoss) / float(ENET_PEER_PACKET_LOSS_SCALE);
    }
    return measured;
}

void net::NetworkTransport::kick(PeerId id)
{
    const std::lock_guard lock(mutex);
    if (auto it = peers.find(id); it != peers.end())
        enet_peer_disconnect_later(it->second, 0);
}