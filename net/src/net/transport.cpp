#include "net/transport.hpp"

#include <memory>
#include <stdexcept>
#include <string>
#include <enet/enet.h>

#include "core/strings.hpp"

net::NetworkTransport::NetworkTransport() {
    enet_initialize();
}

net::NetworkTransport::~NetworkTransport() {
    shutdown();
    enet_host_destroy(client);
    enet_deinitialize();
}

void net::NetworkTransport::start(u16 port, size_t maxPeers, const std::string& host) {

    ENetAddress _address;
    _address.host = ENET_HOST_ANY;
    if (!host.empty())
        enet_address_set_host(&_address, host.c_str());
    _address.port = port;

    client = enet_host_create (&_address, maxPeers, 3, 0, 0 );

    if (client == nullptr)
    {
        throw std::runtime_error("An error occurred while trying to create an ENet client host.");
    }

    _state = Connected;
}

void net::NetworkTransport::connect(const std::string& address) {

    shutdown();

    client = enet_host_create (nullptr, 1, 3, 0, 0 );

    if (client == nullptr)
    {
        throw std::runtime_error("An error occurred while trying to create an ENet client host.");
    }

    std::vector<std::string> address_split = util::split(address,':');

    ENetAddress _address;
    enet_address_set_host(&_address, address_split[0].c_str());
    _address.port = std::stoi(address_split[1]);

    peer = enet_host_connect(client, &_address, 3, 0);
    if (peer == nullptr) {
        throw std::runtime_error("No available peers for initiating connection.");
    }

    _state = Connecting;

}

void net::NetworkTransport::shutdown()
{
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


void net::NetworkTransport::poll(std::vector<Event> &out, u32 timeoutMs) {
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
    if (client)
        enet_host_flush(client);
}

void net::NetworkTransport::send(PeerId peer, u8 channel, std::span<const u8> data, bool reliable) {
    ENetPacket* packet = enet_packet_create(
     data.data(),
     data.size(),
     reliable ? ENET_PACKET_FLAG_RELIABLE : 0
    );
    enet_peer_send(peers[peer], 0, packet);
}

void net::NetworkTransport::broadcast(u8 channel, std::span<const u8> data, PeerId except, bool reliable) {
    for (auto& [peerId, enetPeer] : peers) {

        if (peerId == except) {
            continue;
        }

        send(peerId,channel,data,reliable);
    }
}

void net::NetworkTransport::kick(PeerId id)
{
    if (auto it = peers.find(id); it != peers.end())
        enet_peer_disconnect_later(it->second, 0);
}