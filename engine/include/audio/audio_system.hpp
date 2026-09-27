#pragma once
#include <cstdio>
#include <memory>
#include <optional>
#include <array>
#include <span>
#include <vector>
#include <string>
#include <core/types.hpp>

#include "audio/music_stream.hpp"
#include "ecs/world.hpp"
#include "math/vector.hpp"

class Engine;

namespace audio {

    enum class SoundGroup : int {
        Master,
        Sfx,
        Music,
        Voice,
        UI,

        ExtraChannel1,
        ExtraChannel2,
        ExtraChannel3,

        Count
    };

    struct SoundHandle {
        u32 index = UINT32_MAX;
        u32 generation = 0;
    };

    struct SoundClip {
        std::vector<i16> pcm;
        u32 channels = 0;
        u32 sampleRate = 0;
        u64 frameCount = 0;
        u64 loopStart = 0;
        u64 loopEnd = 0;
        bool hasLoop = false;
    };

    enum class FadeCurve : int {
        Linear,
        Square,
        SquareRoot,
        Sine
    };

    float fade_gain(FadeCurve curve, float t);

    struct PlayParams {
        SoundGroup group = SoundGroup::Sfx;
        bool spatial = true;
        math::vec3 position{};
        float volume = 1.0f;
        float pitch = 1.0f;
        float minDistance = 1.0f;
        float maxDistance = 1000.0f;
        float rolloff = 1.0f;
        float fadeDistance = 0.0f;
        bool listenerCone = true;
        bool force_loop = false;
        float startAt = 0.0f;
        float fadeIn = 0.0f;
        float fadeOut = 0.0f;
        FadeCurve fadeCurve = FadeCurve::Linear;
        float lowPass = 0.0f;
        u32 maxInstances = 6;
    };

    struct MusicPlayParams {
        bool fadeIn = true;
        bool cutPrevious = false;
        float volume = 1.0f;
        float pitch = 1.0f;
        float fadeInTime = -1.0f;
        float fadeOutTime = -1.0f;
        u64 startFrame = 0;
    };

    struct ListenerCone {
        float innerDegrees = 0.0f;
        float outerDegrees = 0.0f;
        float innerDistance = 1.0f;
        float outerDistance = 1.0f;
    };

    using ClipHandle = u32;

    class AudioSystem {
        public:
        AudioSystem();

        float musicFadingTime = 1.0f;

        ~AudioSystem();
        AudioSystem(const AudioSystem&) = delete;
        AudioSystem& operator=(const AudioSystem&) = delete;

        void set_group_volume(SoundGroup g, float volume);
        float get_group_volume(SoundGroup g);

        void set_low_pass(SoundGroup g, float cutoff);

        void set_listener_focus(math::vec3 lookAt, float blend);
        void set_listener_cone(ListenerCone cone) { listenerCone = cone; }
        void set_world_scale(float unitsPerMeter) { worldToAudio = 1.0f / unitsPerMeter; }

        SoundHandle play(ClipHandle,PlayParams params);
        void stop(SoundHandle handle);
        void set_sound_position(SoundHandle handle, math::vec3 position);
        void set_sound_volume(SoundHandle handle, float volume);
        void set_sound_pitch(SoundHandle handle, float pitch);
        void set_sound_low_pass(SoundHandle handle, float cutoff);
        bool sound_playing(SoundHandle handle) const;
        bool sound_looping(SoundHandle handle) const;
        float sound_cursor(SoundHandle handle) const;

        void set_music_decoder(MusicDecoder decoder);
        bool play_music(std::span<const byte> file, bool fadeIn=true);
        bool play_music(std::unique_ptr<MusicStream> stream, bool fadeIn=true);
        bool play_music(std::span<const byte> file, const MusicPlayParams& params);
        bool play_music(std::unique_ptr<MusicStream> stream, const MusicPlayParams& params);
        void stop_music(bool fadeOut=true);
        void set_music_params(float volume, float pitch);
        bool music_playing() const;
        u64 music_length() const;
        u32 music_sample_rate() const;
        void seek_music(u64 frame);
        u64 music_cursor() const;

        ClipHandle load_clip(SoundClip clip);
        const SoundClip* clip(ClipHandle handle) const;

        bool begin_capture(const std::string& path);
        void capture(double seconds);
        void end_capture();
        bool capturing() const { return captureFile != nullptr; }

        void update(Engine &engine, float dt);
        void update_fades(float dt);

    private:
        float heard_volume(const PlayParams& params) const;

        struct SysImpl;
        std::unique_ptr<SysImpl> impl;
        std::vector<std::unique_ptr<SoundClip>> clips;
        MusicDecoder musicDecoder;
        u32 deviceId;
        std::FILE* captureFile = nullptr;
        double captureTime = 0.0;
        u64 captureFrames = 0;
        std::vector<float> captureMix;
        std::vector<i16> captureSamples;
        std::optional<math::vec3> listenerFocus;
        float listenerBlend = 0.0f;
        math::vec3 listenerPosition{};
        math::vec3 listenerForward{0.0f, 0.0f, -1.0f};
        ListenerCone listenerCone;
        float worldToAudio = 1.0f / 10.0f;
    };

    struct AudioEmitter {

        SoundHandle handle;

    };

    namespace scene
    {
        void update_emitters(ecs::World& world, AudioSystem& system);
    }

    constexpr u32 invalid_handle = UINT32_MAX;
}
