#ifdef __SWITCH__

#include <enet/enet.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstring>
#include <netinet/in.h>
#include <sys/socket.h>

// libnx has no sendmsg or recvmsg and ENet sends everything with them
// the linker points ENet at these instead
extern "C" int __wrap_enet_socket_send(ENetSocket socket, const ENetAddress* address, const ENetBuffer* buffers,
                                       size_t count)
{
    std::array<char, ENET_PROTOCOL_MAXIMUM_MTU> packet;
    size_t size = 0;
    for (size_t i = 0; i < count; ++i)
    {
        if (size + buffers[i].dataLength > packet.size())
            return -1;
        std::memcpy(packet.data() + size, buffers[i].data, buffers[i].dataLength);
        size += buffers[i].dataLength;
    }

    sockaddr_in to{};
    if (address)
    {
        to.sin_family = AF_INET;
        to.sin_port = htons(address->port);
        to.sin_addr.s_addr = address->host;
    }
    const auto sent = sendto(socket, packet.data(), size, MSG_NOSIGNAL,
                             address ? reinterpret_cast<sockaddr*>(&to) : nullptr, address ? sizeof(to) : 0);
    if (sent < 0)
        return errno == EWOULDBLOCK || errno == EAGAIN ? 0 : -1;
    return int(sent);
}

extern "C" int __wrap_enet_socket_receive(ENetSocket socket, ENetAddress* address, ENetBuffer* buffers, size_t count)
{
    // one byte more shows when a packet was too big
    std::array<char, ENET_PROTOCOL_MAXIMUM_MTU + 1> packet;
    sockaddr_in from{};
    socklen_t fromSize = sizeof(from);
    const auto received =
        recvfrom(socket, packet.data(), packet.size(), MSG_NOSIGNAL, reinterpret_cast<sockaddr*>(&from), &fromSize);
    if (received < 0)
        return errno == EWOULDBLOCK || errno == EAGAIN ? 0 : -1;

    size_t done = 0;
    for (size_t i = 0; i < count && done < size_t(received); ++i)
    {
        const size_t part = std::min(buffers[i].dataLength, size_t(received) - done);
        std::memcpy(buffers[i].data, packet.data() + done, part);
        done += part;
    }
    if (done < size_t(received))
        return -1;

    if (address)
    {
        address->host = from.sin_addr.s_addr;
        address->port = ntohs(from.sin_port);
    }
    return int(received);
}

extern "C" int __real_enet_socket_set_option(ENetSocket socket, ENetSocketOption option, int value);

// every socket shares a few MB and ENet asks for 512 KB each so the console picks the sizes
extern "C" int __wrap_enet_socket_set_option(ENetSocket socket, ENetSocketOption option, int value)
{
    if (option == ENET_SOCKOPT_RCVBUF || option == ENET_SOCKOPT_SNDBUF)
        return 0;
    return __real_enet_socket_set_option(socket, option, value);
}

#endif
