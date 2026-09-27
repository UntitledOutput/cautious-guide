#include "audio/audio_system.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace
{
    constexpr u32 rate = 48000;

    audio::SoundClip tone(float hertz, float seconds)
    {
        audio::SoundClip clip;
        clip.channels = 1;
        clip.sampleRate = rate;
        clip.frameCount = u64(seconds * float(rate));
        for (u64 i = 0; i < clip.frameCount; ++i)
            clip.pcm.push_back(i16(16000.0 * std::sin(6.283185307 * double(hertz) * double(i) / double(rate))));
        return clip;
    }

    struct Recording
    {
        audio::AudioSystem audio;
        std::string path = (std::filesystem::temp_directory_path() / "engine_audio_test.wav").string();

        Recording()
        {
            audio.set_group_volume(audio::SoundGroup::UI, 1.0f);
            REQUIRE(audio.begin_capture(path));
        }

        ~Recording()
        {
            audio.end_capture();
            std::filesystem::remove(path);
        }

        void run(float seconds)
        {
            constexpr float step = 1.0f / 60.0f;
            for (int i = 0; i < int(std::lround(seconds / step)); ++i)
            {
                audio.update_fades(step);
                audio.capture(step);
            }
        }

        std::vector<float> levels(float window)
        {
            audio.end_capture();
            std::ifstream file(path, std::ios::binary);
            const std::vector<char> bytes((std::istreambuf_iterator<char>(file)), {});
            const auto* samples = reinterpret_cast<const i16*>(bytes.data() + 44);
            const size_t count = (bytes.size() - 44) / 2, span = size_t(window * float(rate)) * 2;
            std::vector<float> out;
            for (size_t at = 0; at + span <= count; at += span)
            {
                double sum = 0.0;
                for (size_t i = at; i < at + span; ++i)
                    sum += double(samples[i]) * double(samples[i]);
                out.push_back(float(std::sqrt(sum / double(span))));
            }
            return out;
        }
    };

    audio::PlayParams flat() { return {.group = audio::SoundGroup::UI, .spatial = false}; }
}

TEST_CASE("fade curves meet at both ends")
{
    for (const auto curve :
         {audio::FadeCurve::Linear, audio::FadeCurve::Square, audio::FadeCurve::SquareRoot, audio::FadeCurve::Sine})
    {
        CHECK(audio::fade_gain(curve, 0.0f) == doctest::Approx(0.0f));
        CHECK(audio::fade_gain(curve, 1.0f) == doctest::Approx(1.0f));
    }
    CHECK(audio::fade_gain(audio::FadeCurve::Square, 0.5f) == doctest::Approx(0.25f));
    CHECK(audio::fade_gain(audio::FadeCurve::SquareRoot, 0.25f) == doctest::Approx(0.5f));
}

TEST_CASE("sounds fade in and out")
{
    Recording r;
    const audio::ClipHandle clip = r.audio.load_clip(tone(1000.0f, 4.0f));
    audio::PlayParams params = flat();
    params.fadeIn = 1.0f;
    params.fadeOut = 0.5f;
    const audio::SoundHandle handle = r.audio.play(clip, params);
    r.run(1.5f);
    CHECK(r.audio.sound_playing(handle));
    r.audio.stop(handle);
    CHECK_FALSE(r.audio.sound_playing(handle));
    r.run(1.0f);
    const std::vector<float> level = r.levels(0.1f);
    REQUIRE(level.size() >= 25);
    const float full = level[13];
    CHECK(full > 1000.0f);
    CHECK(level[0] < full * 0.1f);
    CHECK(level[5] / full == doctest::Approx(0.55f).epsilon(0.05));
    CHECK(level[17] / full == doctest::Approx(0.5f).epsilon(0.08));
    CHECK(level[21] == doctest::Approx(0.0f));
}

TEST_CASE("a sound without a fade stops at once")
{
    Recording r;
    const audio::SoundHandle handle = r.audio.play(r.audio.load_clip(tone(1000.0f, 2.0f)), flat());
    r.run(0.5f);
    r.audio.stop(handle);
    r.run(0.5f);
    const std::vector<float> level = r.levels(0.1f);
    CHECK(level[4] > 1000.0f);
    CHECK(level[5] < level[4] * 0.02f);
    CHECK(level[6] == doctest::Approx(0.0f));
}

TEST_CASE("a voice low pass darkens only its own sound")
{
    Recording r;
    const audio::SoundHandle handle = r.audio.play(r.audio.load_clip(tone(2000.0f, 4.0f)), flat());
    r.run(0.5f);
    r.audio.set_sound_low_pass(handle, 2000.0f);
    r.run(0.5f);
    r.audio.set_sound_low_pass(handle, 200.0f);
    r.run(0.5f);
    r.audio.set_sound_low_pass(handle, 0.0f);
    r.run(0.5f);
    const std::vector<float> level = r.levels(0.1f);
    REQUIRE(level.size() >= 20);
    const float full = level[3];
    CHECK(level[8] / full == doctest::Approx(0.707f).epsilon(0.08));
    CHECK(level[13] / full < 0.15f);
    CHECK(level[18] / full == doctest::Approx(1.0f).epsilon(0.02));
}

TEST_CASE("volume and pitch change without restarting the sound")
{
    Recording r;
    const audio::SoundHandle handle = r.audio.play(r.audio.load_clip(tone(500.0f, 8.0f)), flat());
    r.run(0.5f);
    const float before = r.audio.sound_cursor(handle);
    r.audio.set_sound_volume(handle, 0.5f);
    r.audio.set_sound_pitch(handle, 2.0f);
    r.run(0.5f);
    CHECK(r.audio.sound_playing(handle));
    CHECK(r.audio.sound_cursor(handle) - before == doctest::Approx(1.0f).epsilon(0.05));
    const std::vector<float> level = r.levels(0.1f);
    CHECK(level[8] / level[3] == doctest::Approx(0.5f).epsilon(0.03));
}

TEST_CASE("fading voices give way when every voice is busy")
{
    Recording r;
    const audio::ClipHandle clip = r.audio.load_clip(tone(300.0f, 4.0f));
    audio::PlayParams params = flat();
    params.maxInstances = 0;
    params.fadeOut = 10.0f;
    params.force_loop = true;
    std::vector<audio::SoundHandle> handles;
    for (int i = 0; i < 64; ++i)
        handles.push_back(r.audio.play(clip, params));
    r.audio.stop(handles[20]);
    const audio::SoundHandle extra = r.audio.play(clip, params);
    CHECK(r.audio.sound_playing(extra));
    CHECK(std::count_if(handles.begin(), handles.end(),
                        [&](audio::SoundHandle h) { return r.audio.sound_playing(h); }) == 63);
}
