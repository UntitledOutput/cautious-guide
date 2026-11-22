#include "animation/animation_system.hpp"
#include "animation/animator.hpp"
#include "animation/pose.hpp"

#include <doctest/doctest.h>

#include <string>
#include <vector>

namespace
{
    constexpr float frame = 1.0f / 60.0f;

    struct Rig
    {
        graphics::ModelAsset asset;
        Animator animator;
        Pose pose;

        Rig()
        {
            asset.nodes.resize(2);
            asset.nodes[0].name = "legs";
            asset.nodes[1].name = "chest";
            asset.nodes[1].parent = 0;
            animator.layers.resize(2);
            animator.layers[1].layerMask.includedBones = {1};
            animator.layers[1].stopped = true;
        }

        AnimationRef add(const std::string& name, float from, float to, float seconds, bool loop = true)
        {
            graphics::AnimationData clip;
            clip.name = name;
            clip.duration = seconds;
            clip.loop = loop;
            for (u32 node = 0; node < 2; ++node)
            {
                graphics::AnimationData::Channel c;
                c.node = node;
                c.times = {0.0f, seconds};
                c.values = {{from, 0, 0, 0}, {to, 0, 0, 0}};
                clip.channels.push_back(c);
            }
            asset.animations.push_back(clip);
            return {0, u32(asset.animations.size() - 1)};
        }

        void step(float seconds = frame, bool evaluate = true)
        {
            animation::run_layers(
                animator, pose, asset,
                [&](graphics::ModelHandle) -> const std::vector<graphics::AnimationData>& { return asset.animations; },
                evaluate, seconds);
        }

        AnimationLayer& body() { return animator.layers[0]; }
        AnimationLayer& upper() { return animator.layers[1]; }
        float legs() const { return pose.local[0].t.x; }
        float chest() const { return pose.local[1].t.x; }

        animation::ActiveAnims face(MaterialAnimator& ma)
        {
            return animation::followed_anims(
                ma, &animator, asset,
                [&](graphics::ModelHandle) -> const std::vector<graphics::AnimationData>& { return asset.animations; });
        }
    };

    graphics::MaterialAnimData face_clip(const std::string& name, bool params, bool patterns)
    {
        graphics::MaterialAnimData a;
        a.name = name;
        a.frameCount = 60;
        if (params)
            a.params.push_back({0, "eye", 0, {1.0f}});
        if (patterns)
            a.patterns.push_back({0, {"mouth"}, 0, {1}});
        return a;
    }
}

TEST_CASE("animation: the first clip starts without a blend")
{
    Rig rig;
    rig.body().play(rig.add("wait", 4, 4, 1), 10 * frame);
    rig.step();
    CHECK(rig.legs() == doctest::Approx(4.0f));
    CHECK(rig.body().blend.progress() == doctest::Approx(1.0f));
}

TEST_CASE("animation: a clip blends in from the pose shown last over its own time")
{
    Rig rig;
    const AnimationRef wait = rig.add("wait", 0, 0, 1), walk = rig.add("walk", 10, 10, 1);
    rig.body().play(wait, 0);
    rig.step();
    rig.body().play(walk, 4 * frame);
    for (const float want : {2.5f, 5.0f, 7.5f, 10.0f, 10.0f})
    {
        rig.step();
        CHECK(rig.legs() == doctest::Approx(want));
        CHECK(rig.chest() == doctest::Approx(want));
    }
    CHECK_FALSE(rig.body().blend.active());
}

TEST_CASE("animation: a clip can start during a blend without a jump")
{
    Rig rig;
    const AnimationRef a = rig.add("a", 0, 0, 1), b = rig.add("b", 10, 10, 1), c = rig.add("c", -5, -5, 1);
    rig.body().play(a, 0);
    rig.step();
    rig.body().play(b, 4 * frame);
    rig.step();
    rig.step();
    CHECK(rig.legs() == doctest::Approx(5.0f));
    rig.body().play(c, 10 * frame);
    rig.step();
    CHECK(rig.legs() == doctest::Approx(4.0f));
    for (int i = 0; i < 9; ++i)
        rig.step();
    CHECK(rig.legs() == doctest::Approx(-5.0f));
}

TEST_CASE("animation: a hidden model starts its next clip without a blend")
{
    Rig rig;
    const AnimationRef a = rig.add("a", 0, 0, 1), b = rig.add("b", 10, 10, 1);
    rig.body().play(a, 0);
    rig.step();
    rig.step(frame, false);
    rig.body().play(b, 10 * frame);
    rig.step();
    CHECK(rig.legs() == doctest::Approx(10.0f));
}

TEST_CASE("animation: the upper half blends on its own and falls back to the body")
{
    Rig rig;
    const AnimationRef walk = rig.add("walk", 0, 0, 1), aim = rig.add("aim", 8, 8, 1);
    rig.body().play(walk, 0);
    rig.step();
    CHECK_FALSE(rig.upper().playing());
    rig.upper().play(aim, 4 * frame);
    rig.step();
    CHECK(rig.chest() == doctest::Approx(2.0f));
    CHECK(rig.legs() == doctest::Approx(0.0f));
    for (int i = 0; i < 3; ++i)
        rig.step();
    CHECK(rig.chest() == doctest::Approx(8.0f));
    rig.upper().stop(2 * frame);
    CHECK_FALSE(rig.upper().playing());
    rig.step();
    CHECK(rig.chest() == doctest::Approx(4.0f));
    rig.step();
    CHECK(rig.chest() == doctest::Approx(0.0f));
}

TEST_CASE("animation: a partner clip mixes in at the same phase")
{
    Rig rig;
    const AnimationRef walk = rig.add("walk", 0, 40, 40 * frame), run = rig.add("run", 100, 132, 32 * frame);
    rig.body().play(walk, 0, 19 * frame);
    rig.body().mixAnimation = run;
    rig.body().mixWeight = 0.25f;
    rig.step();
    CHECK(rig.legs() == doctest::Approx(20.0f * 0.75f + 116.0f * 0.25f));
    rig.body().mixWeight = 1.0f;
    rig.step(0);
    CHECK(rig.legs() == doctest::Approx(116.0f));
    rig.body().mixWeight = 0.0f;
    rig.step(0);
    CHECK(rig.legs() == doctest::Approx(20.0f));
}

TEST_CASE("animation: the speed can change every frame")
{
    Rig rig;
    rig.body().play(rig.add("walk", 0, 60, 1), 0);
    float want = 0;
    for (const float speed : {1.0f, 0.5f, 2.0f, 0.0f})
    {
        rig.body().handler.animationSpeed = speed;
        rig.step();
        want += speed;
        CHECK(rig.legs() == doctest::Approx(want));
    }
}

TEST_CASE("animation: transitions still blend two running clips")
{
    Rig rig;
    const AnimationRef a = rig.add("a", 0, 0, 1);
    rig.add("b", 10, 10, 1);
    rig.animator.layers.resize(1);
    rig.body().handler.currentAnimation = a;
    AnimationTransition t;
    t.sourceName = "*";
    t.destinationName = t.trigger = "b";
    t.duration = 4 * frame;
    rig.body().transitions = {t};
    rig.body().queuedTriggers = {"b"};
    rig.step();
    CHECK(rig.body().handler.transitioning());
    CHECK(rig.legs() == doctest::Approx(2.5f));
    for (int i = 0; i < 4; ++i)
        rig.step();
    CHECK_FALSE(rig.body().handler.transitioning());
    CHECK(rig.legs() == doctest::Approx(10.0f));
    CHECK(rig.animator.shown.empty());
}

TEST_CASE("animation: faces follow the upper clip and fall back to another clip")
{
    Rig rig;
    const AnimationRef walk = rig.add("walk", 0, 0, 1), swing = rig.add("swing", 0, 0, 1);
    rig.asset.materialAnims = {face_clip("wait", true, false), face_clip("swing", false, true)};
    rig.body().play(walk, 0);
    rig.step();

    MaterialAnimator ma;
    CHECK(rig.face(ma).material.empty());

    ma.upperLayer = 1;
    ma.fallbackClip = "wait";
    auto face = rig.face(ma);
    REQUIRE(face.material.size() == 1);
    CHECK(face.material[0].index == 0);
    CHECK(face.material[0].frame == 0.0f);
    CHECK_FALSE(ma.ownPatterns);

    rig.upper().play(swing, 0);
    rig.step();
    face = rig.face(ma);
    REQUIRE(face.material.size() == 2);
    CHECK(face.material[0].index == 0);
    CHECK(face.material[0].params);
    CHECK_FALSE(face.material[0].patterns);
    CHECK(face.material[1].index == 1);
    CHECK(face.material[1].frame == doctest::Approx(1.0f));
    CHECK(ma.ownPatterns);

    rig.upper().stop(0);
    rig.step();
    CHECK(rig.face(ma).material.size() == 1);
}
