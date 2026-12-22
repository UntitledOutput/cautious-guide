#include "input/pad_motion.hpp"
#include "math/quaternion.hpp"

#include <doctest/doctest.h>

#include <cmath>

namespace
{
    struct HeldPad
    {
        input::PadMotion motion;
        math::quat held = math::quat::identity();
        math::vec3 drift{};
        u64 time = 5000;
        u64 every = 5000;
        float turned = 0.0f;

        void sample(math::vec3 worldTurn)
        {
            const float seconds = float(every) * 1e-6f, speed = math::length(worldTurn);
            time += every;
            motion.add_gyro(math::rotate(math::conjugate(held), worldTurn) + drift, time);
            if (speed > 0.0f)
                held = math::normalize(math::angle_axis(speed * seconds, worldTurn / speed) * held);
            motion.add_accel(up() * 9.81f, time);
        }

        void turn(math::vec3 worldTurn, float seconds)
        {
            for (int i = 0; i < int(std::lround(seconds * 1e6f / float(every))); ++i)
            {
                motion.begin_frame();
                sample(worldTurn);
                turned += motion.turned();
            }
        }

        math::vec3 up() const { return math::rotate(math::conjugate(held), {0.0f, 1.0f, 0.0f}); }

        float off() const { return math::degrees(std::acos(std::min(math::dot(up(), motion.up()), 1.0f))); }
    };

    math::quat about(float degrees, math::vec3 axis) { return math::angle_axis(math::radians(degrees), axis); }
}

TEST_CASE("pad motion: a turn adds up around the true vertical, however the pad is held")
{
    for (const math::quat held : {math::quat::identity(), about(45.0f, {1, 0, 0}), about(90.0f, {1, 0, 0}),
                                  about(90.0f, {0, 0, 1}), about(-120.0f, math::normalize(math::vec3{1, 1, 1}))})
        for (const u64 every : {1000u, 4000u, 5000u, 15000u})
        {
            HeldPad pad;
            pad.held = held;
            pad.every = every;
            pad.turn({}, 0.1f);
            pad.turn({0.0f, math::radians(90.0f), 0.0f}, 0.9f);
            CHECK(math::degrees(pad.turned) == doctest::Approx(81.0f).epsilon(0.005));
            pad.turn({0.0f, math::radians(-90.0f), 0.0f}, 0.9f);
            CHECK(std::abs(math::degrees(pad.turned)) < 0.5f);
            CHECK(pad.off() < 0.5f);
        }
}

TEST_CASE("pad motion: tilting moves up at once, and doesn't turn")
{
    HeldPad pad;
    pad.turn({}, 0.1f);
    pad.turn({math::radians(120.0f), 0.0f, 0.0f}, 0.5f);
    CHECK(pad.off() < 0.5f);
    CHECK(math::degrees(std::acos(pad.motion.up().y)) == doctest::Approx(60.0f).epsilon(0.01));
    CHECK(std::abs(pad.turned) < 1e-3f);
}

TEST_CASE("pad motion: the first sample already knows which way is down")
{
    HeldPad pad;
    pad.held = about(70.0f, {1, 0, 0});
    CHECK_FALSE(pad.motion.active());
    pad.sample({});
    CHECK(pad.motion.active());
    CHECK(pad.off() < 0.1f);
}

TEST_CASE("pad motion: a shove doesn't change which way is down for long")
{
    HeldPad pad;
    pad.turn({}, 1.0f);
    for (int i = 0; i < 20; ++i)
    {
        pad.time += pad.every;
        pad.motion.add_gyro({}, pad.time);
        pad.motion.add_accel({25.0f, 9.81f, 0.0f}, pad.time);
    }
    CHECK(pad.off() < 1.0f);
}

TEST_CASE("pad motion: a pad lying still stops drifting")
{
    HeldPad pad;
    pad.drift = {0.01f, 0.02f, -0.01f};
    pad.turn({}, 1.1f);
    pad.turned = 0.0f;
    pad.turn({}, 60.0f);
    CHECK(std::abs(math::degrees(pad.turned)) < 0.1f);
    CHECK(pad.off() < 0.5f);
}

TEST_CASE("pad motion: a steady turn isn't taken for drift")
{
    HeldPad pad;
    pad.turn({0.0f, math::radians(10.0f), 0.0f}, 3.0f);
    CHECK(math::degrees(pad.turned) == doctest::Approx(30.0f).epsilon(0.01));
}

TEST_CASE("pad motion: a long gap or a clock running backwards adds nothing")
{
    HeldPad pad;
    pad.turn({}, 0.1f);
    pad.time += 3000000;
    pad.motion.begin_frame();
    pad.motion.add_gyro({0.0f, 5.0f, 0.0f}, pad.time);
    CHECK(pad.motion.turned() == 0.0f);
    pad.motion.add_gyro({0.0f, 5.0f, 0.0f}, 10);
    CHECK(pad.motion.turned() == 0.0f);
    pad.motion.clear();
    CHECK_FALSE(pad.motion.active());
    CHECK(math::length(pad.motion.rate()) == 0.0f);
}
