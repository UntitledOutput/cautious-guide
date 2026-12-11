#include "ecs/world.hpp"
#include "math/math.hpp"
#include "physics/world.hpp"
#include "scene/transform.hpp"

#include <doctest/doctest.h>

#include <vector>

namespace
{
    constexpr float walk = 0.96f, fall = 0.02f;

    struct Course
    {
        physics::PhysicsWorld physics;
        ecs::World world;
        ecs::Entity walker = world.create();
        std::vector<math::vec3> corners;
        std::vector<u32> indices;

        void quad(math::vec3 a, math::vec3 b, math::vec3 c, math::vec3 d)
        {
            const u32 first = u32(corners.size());
            corners.insert(corners.end(), {a, b, c, d});
            for (const u32 i : {0u, 1u, 2u, 0u, 2u, 3u})
                indices.push_back(first + i);
        }

        void floor(float from, float to, float low, float high)
        {
            quad({from, low, 50}, {to, high, 50}, {to, high, -50}, {from, low, -50});
        }

        void wall(float x, float low, float high)
        {
            quad({x, low, 50}, {x, high, 50}, {x, high, -50}, {x, low, -50});
        }

        void drop(float x, float low, float high)
        {
            quad({x, high, 50}, {x, low, 50}, {x, low, -50}, {x, high, -50});
        }

        scene::Transform& place(float x, float y)
        {
            const ecs::Entity stage = world.create();
            world.add<scene::Transform>(stage);
            auto& mesh = world.add<physics::Collider>(stage);
            mesh.shape = physics::ShapeType::Mesh;
            mesh.mesh.id = physics.create_mesh(corners, indices);
            auto& body = world.add<physics::Collider>(walker);
            body.shape = physics::ShapeType::Capsule;
            body.capsule.radius = 6.0f;
            body.capsule.halfHeight = 3.5f;
            body.offset.y = 9.5f;
            auto& cc = world.add<physics::CharacterController>(walker);
            cc.stepHeight = 5.8f;
            cc.stepSpeed = 0.5f;
            cc.snapDistance = 0.3f;
            cc.lookAhead = 4.0f;
            cc.skin = 0.05f;
            auto& t = world.add<scene::Transform>(walker);
            t.position = {x, y, 0};
            return t;
        }

        const physics::CharacterController& state() { return world.get<physics::CharacterController>(walker); }

        void go(int frames, math::vec3 step = {walk, -fall, 0})
        {
            for (int i = 0; i < frames; ++i)
                physics.move_character(world, walker, step);
        }
    };
}

TEST_CASE("character: walks over steps lower than its round bottom, a little slower")
{
    for (const float height : {1.0f, 3.0f, 5.5f})
    {
        CAPTURE(height);
        Course c;
        c.floor(-100, 0, 0, 0);
        c.wall(0, 0, height);
        c.floor(0, 100, height, height);
        const auto& t = c.place(-20, 0.1f);
        int frames = 0;
        while (t.position.x < 1.0f && frames < 60)
        {
            c.go(1);
            ++frames;
        }
        CHECK(frames >= 22);
        CHECK(frames <= 34);
        CHECK(t.position.y == doctest::Approx(height).epsilon(0.1));
        CHECK(c.state().grounded);
    }
}

TEST_CASE("character: a step higher than its round bottom is a wall")
{
    Course c;
    c.floor(-100, 0, 0, 0);
    c.wall(0, 0, 7);
    c.floor(0, 100, 7, 7);
    const auto& t = c.place(-20, 0.1f);
    c.go(120);
    CHECK(t.position.x < -5.9f);
    CHECK(t.position.y < 0.2f);
    CHECK(c.state().hitWall);
}

TEST_CASE("character: stays on the ground where a floor falls away")
{
    Course c;
    c.floor(-100, 0, 0, 0);
    c.floor(0, 100, 0, -70);
    const auto& t = c.place(-10, 0.1f);
    c.go(4);
    for (int i = 0; i < 60; ++i)
    {
        c.go(1);
        CHECK(c.state().grounded);
    }
    CHECK(t.position.y < -20.0f);
}

TEST_CASE("character: walking off a drop does not pull it down")
{
    Course c;
    c.floor(-100, 0, 0, 0);
    c.drop(0, -20, 0);
    c.floor(0, 100, -20, -20);
    const auto& t = c.place(-10, 0.1f);
    c.go(20);
    CHECK_FALSE(c.state().grounded);
    CHECK(t.position.y > -8.0f);
}

TEST_CASE("character: standing past an edge reports where it touches")
{
    Course c;
    c.floor(-100, 0, 0, 0);
    c.drop(0, -20, 0);
    c.place(3, 0.1f);
    c.go(60, {0, -0.05f, 0});
    CHECK(c.state().grounded);
    CHECK(c.state().groundOffset.x == doctest::Approx(-3.0f).epsilon(0.05));
    CHECK(c.state().groundOffset.y > 0.3f);
}

TEST_CASE("character: stays still in the middle of a gap narrower than itself")
{
    for (const float width : {11.0f, 9.0f})
        for (const float push : {-walk, 0.0f, walk})
        {
            CAPTURE(width);
            CAPTURE(push);
            Course c;
            c.floor(-100, 100, 0, 0);
            c.wall(width * 0.5f, -5, 40);
            c.drop(-width * 0.5f, -5, 40);
            const auto& t = c.place(0.3f, 0.1f);
            c.go(20, {push, -fall, 0});
            for (int i = 0; i < 20; ++i)
            {
                const math::vec3 before = t.position;
                c.go(1, {push, -fall, 0});
                CHECK(math::length(t.position - before) < 0.05f);
            }
            CHECK(math::abs(t.position.x) < 1.0f);
            CHECK(t.position.y > -0.1f);
            CHECK(t.position.y < 1.0f);
        }
}

TEST_CASE("character: slides along a wall into a corner and rests against both")
{
    Course c;
    c.floor(-100, 100, 0, 0);
    c.wall(20, -5, 40);
    c.quad({-100, -5, 20}, {100, -5, 20}, {100, 40, 20}, {-100, 40, 20});
    c.quad({-100, 40, 20}, {100, 40, 20}, {100, -5, 20}, {-100, -5, 20});
    const auto& t = c.place(0, 0.1f);
    c.go(120, {walk, -fall, walk * 0.5f});
    CHECK(t.position.x == doctest::Approx(14).epsilon(0.02));
    CHECK(t.position.z == doctest::Approx(14).epsilon(0.02));
    CHECK(t.position.y < 0.2f);
}
