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
