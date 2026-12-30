#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/strings.hpp"
#include "net/event.hpp"

struct _ENetHost;
struct _ENetPeer;

namespace net {
    enum NetworkTransportState {
        Disconnected = 0,
        Connecting = 1,
        Connected = 2
    };

    struct PeerStats {
        u32 pingMs = 0;
        u32 jitterMs = 0;
        float packetLoss = 0.0f;
        u32 sentBytesPerSecond = 0;
        u32 receivedBytesPerSecond = 0;
    };

    // everything since the start and without the 28 bytes of ip and udp headers per packet
    struct Traffic {
        u64 sentBytes = 0;
        u64 sentPackets = 0;
        u64 receivedBytes = 0;
        u64 receivedPackets = 0;
    };

    class NetworkTransport {
    public:
        NetworkTransport();
        ~NetworkTransport();
        NetworkTransport(const NetworkTransport&) = delete;
        NetworkTransport& operator=(const NetworkTransport&) = delete;

        void start(u16 port, size_t maxPeers, const std::string& host = {});
        void connect(const std::string& address);
        void shutdown();

        void poll(std::vector<Event> &out, u32 timeoutMs = 0);
        void flush();
        void send(PeerId peer, u8 channel, std::span<const u8> data, bool reliable);
        void broadcast(u8 channel, std::span<const u8> data, PeerId except=UINT32_MAX, bool reliable=true);

        void kick(PeerId id);

        NetworkTransportState state() {return _state;}
        PeerStats stats();
        Traffic traffic();

    private:
        void service(std::vector<Event>& out, u32 timeoutMs);
        void start_keeper();
        void keep_alive();

        std::atomic<NetworkTransportState> _state = Disconnected;

        _ENetHost* client = nullptr;
        _ENetPeer* peer = nullptr;

        std::unordered_map<PeerId, _ENetPeer*> peers;
        PeerId nextPeerId = 1;
        PeerStats measured;
        Traffic counted;
        Traffic countedBefore; // at the last stats
        std::chrono::steady_clock::time_point measuredAt{};

        std::recursive_mutex mutex;
        std::condition_variable_any wake;
        std::thread keeper;
        bool stopping = false;
        std::vector<Event> held;
        std::chrono::steady_clock::time_point polledAt{};
    };
}
