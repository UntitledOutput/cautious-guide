#include "input/action_map.hpp"
#include "input/input.hpp"

#include <doctest/doctest.h>

TEST_CASE("a press waits for the next tick")
{
    input::Input in;
    input::ActionMap actions;
    const input::ActionId jump = actions.add("jump", input::ActionKind::Button);

    actions.inject(jump, {1, 0});
    actions.update(in);
    CHECK(actions.pressed(jump));

    actions.inject(jump, {0, 0});
    actions.update(in);
    CHECK_FALSE(actions.pressed(jump));

    actions.begin_tick();
    CHECK(actions.pressed(jump));
    actions.end_tick();

    actions.begin_tick();
    CHECK_FALSE(actions.pressed(jump));
    actions.end_tick();
}

TEST_CASE("a press is seen once per frame and once per tick")
{
    input::Input in;
    input::ActionMap actions;
    const input::ActionId jump = actions.add("jump", input::ActionKind::Button);

    actions.inject(jump, {1, 0});
    actions.update(in);
    actions.begin_tick();
    CHECK(actions.pressed(jump));
    actions.end_tick();
    CHECK(actions.pressed(jump));

    actions.begin_tick();
    CHECK_FALSE(actions.pressed(jump));
    actions.end_tick();

    actions.inject(jump, {1, 0});
    actions.update(in);
    CHECK_FALSE(actions.pressed(jump));
}

TEST_CASE("a dead zone cuts the length of the stick and keeps its direction")
{
    CHECK(math::length(input::cut_dead_zone({0.07f, 0.07f}, 0.1f)) == 0.0f);
    CHECK(math::length(input::cut_dead_zone({0.0f, 0.0f}, 0.1f)) == 0.0f);

    const math::vec2 half = input::cut_dead_zone({0.55f, 0.0f}, 0.1f);
    CHECK(half.x == doctest::Approx(0.5f));
    CHECK(half.y == 0.0f);

    const math::vec2 slight = input::cut_dead_zone({0.8f, 0.08f}, 0.1f);
    CHECK(slight.y / slight.x == doctest::Approx(0.1f));

    CHECK(math::length(input::cut_dead_zone({1.0f, 1.0f}, 0.1f)) == doctest::Approx(1.0f));
}
