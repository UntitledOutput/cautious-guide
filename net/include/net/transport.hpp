#pragma once

#include <memory>
#include <utility>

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

    class NetworkTransport {
    public:
        NetworkTransport();
        ~NetworkTransport();
        NetworkTransport(const NetworkTransport&) = delete;
        NetworkTransport& operator=(const NetworkTransport&) = delete;

        void start(u16 port, size_t maxPeers, const std::string& host = {}); // for servers
        void connect(const std::string& address); // for clients
        void shutdown();

        void poll(std::vector<Event> &out, u32 timeoutMs = 0);
        void flush();
        void send(PeerId peer, u8 channel, std::span<const u8> data, bool reliable);
        void broadcast(u8 channel, std::span<const u8> data, PeerId except=UINT32_MAX, bool reliable=true);

        void kick(PeerId id);

        NetworkTransportState state() {return _state;}

    private:
        NetworkTransportState _state = Disconnected;


        _ENetHost* client = nullptr;
        _ENetPeer* peer = nullptr;

        std::unordered_map<PeerId, _ENetPeer*> peers;
        PeerId nextPeerId = 1;
    };

}
