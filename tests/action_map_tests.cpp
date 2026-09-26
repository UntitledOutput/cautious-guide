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
