#include "net/transport.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <memory>
#include <span>
#include <thread>
#include <vector>

namespace
{
    using Clock = std::chrono::steady_clock;
    constexpr u16 test_port = 47931;
    constexpr u16 shared_port = 47941;

    size_t count(const std::vector<net::Event>& events, net::EventType type)
    {
        return size_t(std::count_if(events.begin(), events.end(), [&](const net::Event& e) { return e.type == type; }));
    }
}

TEST_CASE("a stalled client stays connected and gets its messages in order")
{
    std::atomic<bool> stop = false;
    std::atomic<bool> dropped = false;
    std::atomic<int> sent = 0;
    std::atomic<bool> listening = false;
    std::thread host(
        [&]
        {
            net::NetworkTransport server;
            server.start(test_port, 2, "127.0.0.1");
            listening = true;
            std::vector<net::Event> events;
            net::PeerId peer = 0;
            auto next = Clock::now();
            while (!stop)
            {
                events.clear();
                server.poll(events, 5);
                for (const net::Event& e : events)
                    if (e.type == net::EventType::Connected)
                        peer = e.peer;
                    else if (e.type == net::EventType::Disconnected)
                        dropped = true;
                if (peer != 0 && Clock::now() >= next && sent < 200)
                {
                    next = Clock::now() + std::chrono::milliseconds(33);
                    const std::array<u8, 1> data{u8(sent++)};
                    server.send(peer, 0, data, true);
                }
            }
        });
    while (!listening)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));

    auto client = std::make_unique<net::NetworkTransport>();
    client->connect("127.0.0.1:47931");
    std::vector<net::Event> events;
    for (const auto end = Clock::now() + std::chrono::seconds(3);
         client->state() != net::Connected && Clock::now() < end;)
        client->poll(events, 5);
    REQUIRE(client->state() == net::Connected);

    std::this_thread::sleep_for(std::chrono::seconds(9));
    CHECK_FALSE(dropped);
    client->poll(events);
    for (const auto end = Clock::now() + std::chrono::seconds(2);
         count(events, net::EventType::Received) < 200 && Clock::now() < end;)
        client->poll(events, 5);

    CHECK(client->state() == net::Connected);
    CHECK(count(events, net::EventType::Disconnected) == 0);
    int expected = 0;
    for (const net::Event& e : events)
        if (e.type == net::EventType::Received)
            CHECK(int(e.data.at(0)) == expected++);
    CHECK(expected == 200);

    client->shutdown();
    CHECK(client->state() == net::Disconnected);
    client.reset();
    stop = true;
    host.join();
}

TEST_CASE("a client and server stalled on the same thread stay connected")
{
    net::NetworkTransport server;
    server.start(shared_port, 2, "127.0.0.1");
    net::NetworkTransport client;
    client.connect("127.0.0.1:47941");
    std::vector<net::Event> atServer, atClient;
    net::PeerId toClient = 0, toServer = 0;
    const std::array<u8, 1> data{1};
    const auto run = [&](std::chrono::milliseconds length)
    {
        for (const auto end = Clock::now() + length; Clock::now() < end;)
        {
            const size_t serverSeen = atServer.size(), clientSeen = atClient.size();
            server.poll(atServer, 1);
            client.poll(atClient, 1);
            for (size_t i = serverSeen; i < atServer.size(); ++i)
                if (atServer[i].type == net::EventType::Connected)
                    toClient = atServer[i].peer;
            for (size_t i = clientSeen; i < atClient.size(); ++i)
                if (atClient[i].type == net::EventType::Connected)
                    toServer = atClient[i].peer;
            if (toClient != 0 && toServer != 0)
            {
                server.send(toClient, 0, data, true);
                client.send(toServer, 0, data, true);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
    };
    run(std::chrono::seconds(1));
    REQUIRE(client.state() == net::Connected);
    REQUIRE(toClient != 0);

    std::this_thread::sleep_for(std::chrono::seconds(9));
    const size_t before = count(atClient, net::EventType::Received);
    run(std::chrono::seconds(1));

    CHECK(client.state() == net::Connected);
    CHECK(count(atClient, net::EventType::Disconnected) == 0);
    CHECK(count(atServer, net::EventType::Disconnected) == 0);
    CHECK(count(atClient, net::EventType::Received) > before);
}

TEST_CASE("the traffic counter keeps growing and isn't disturbed by the stats")
{
    net::NetworkTransport server;
    server.start(shared_port, 2, "127.0.0.1");
    net::NetworkTransport client;
    client.connect("127.0.0.1:47941");
    std::vector<net::Event> atServer, atClient;
    const std::array<u8, 100> data{};
    int sent = 0;
    for (const auto end = Clock::now() + std::chrono::seconds(3); sent < 20 && Clock::now() < end;)
    {
        server.poll(atServer, 1);
        client.poll(atClient, 1);
        if (!atClient.empty())
        {
            client.send(atClient.front().peer, 0, data, true);
            client.flush();
            client.stats();
            ++sent;
        }
    }
    REQUIRE(sent == 20);
    server.poll(atServer, 20);

    const net::Traffic up = client.traffic();
    CHECK(up.sentBytes > 2000);
    CHECK(up.sentPackets >= 20);
    CHECK(server.traffic().receivedBytes > 2000);
    CHECK(client.traffic().sentBytes >= up.sentBytes);
}
