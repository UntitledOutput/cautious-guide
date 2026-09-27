#include "audio/audio_system.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <miniaudio.h>
#include <SDL_audio.h>

#include "core/engine.hpp"
#include "scene/transform.hpp"
#include "math/math.hpp"

struct LowPass {
    ma_lpf_node node;
    float cutoff = 0.0f;
    bool active = false;
};

struct Voice {
    ma_sound sound;
    LowPass lowPass;
    float fade = 1.0f;
    float fadeStep = 0.0f;
    bool stopping = false;
    ma_audio_buffer_ref ref;
    u32 generation = 0;
    bool active = false;
    std::atomic<bool> finished = false;
    u64 startOrder = 0;
    std::string clip;
    u32 clipIndex = UINT32_MAX;
    bool spatial = false;
    audio::PlayParams params;
};

struct MusicSource {
    ma_data_source_base base;
    std::unique_ptr<audio::MusicStream> stream;
};

static MusicSource& music_source(ma_data_source* ds) {
    return *reinterpret_cast<MusicSource*>(ds);
}

static ma_result music_read(ma_data_source* ds, void* out, ma_uint64 frameCount, ma_uint64* framesRead) {
    const u64 done = music_source(ds).stream->read(static_cast<i16*>(out), frameCount);
    if (framesRead)
        *framesRead = done;
    return done == 0 ? MA_AT_END : MA_SUCCESS;
}

static ma_result music_seek(ma_data_source* ds, ma_uint64 frame) {
    return music_source(ds).stream->seek(frame) ? MA_SUCCESS : MA_INVALID_ARGS;
}

static ma_result music_format(ma_data_source* ds, ma_format* fmt, ma_uint32* channels, ma_uint32* rate,
                              ma_channel* map, size_t mapCap) {
    const audio::MusicFormat& f = music_source(ds).stream->format();
    *fmt = ma_format_s16;
    *channels = f.channels;
    *rate = f.sampleRate;
    if (map)
        ma_channel_map_init_standard(ma_standard_channel_map_default, map, mapCap, f.channels);
    return MA_SUCCESS;
}

static ma_result music_cursor(ma_data_source* ds, ma_uint64* cursor) {
    *cursor = music_source(ds).stream->cursor();
    return MA_SUCCESS;
}

static ma_result music_length(ma_data_source* ds, ma_uint64* length) {
    *length = music_source(ds).stream->format().frameCount;
    return MA_SUCCESS;
}

static const ma_data_source_vtable g_musicVtable = {
    music_read, music_seek, music_format, music_cursor, music_length, nullptr, 0
};

struct MusicDeck {
    std::unique_ptr<MusicSource> stream;
    ma_sound sound;
    float activeTime = 0;
    float targetVolume = 1;
    float fadeFrom = 1;
    float fadeInTime = 0;
    float fadeOutTime = -1;
    bool active = false;
    bool ending = false;
};

struct audio::AudioSystem::SysImpl {
    ma_engine engine;
    std::array<ma_sound_group, (size_t)SoundGroup::Count> groups;
    std::array<Voice, 64> voices;
    std::array<LowPass, (size_t)SoundGroup::Count> lowPass;
    std::array<MusicDeck, 2> decks;
    int current = 0;
    u64 nextStartOrder = 0;

    MusicDeck& music() { return decks[size_t(current)]; }
    MusicDeck& ending() { return decks[size_t(current ^ 1)]; }
};

static void release_deck(MusicDeck& deck) {
    if (!deck.active)
        return;
    ma_sound_uninit(&deck.sound);
    ma_data_source_uninit(&deck.stream->base);
    deck.stream.reset();
    deck.active = false;
    deck.ending = false;
}

void audio::AudioSystem::stop_music(bool fadeOut) {
    MusicDeck& deck = impl->music();
    if (!fadeOut) {
        release_deck(deck);
        release_deck(impl->ending());
        return;
    }
    if (!deck.active)
        return;
    release_deck(impl->ending());
    if (deck.fadeOutTime == 0.0f) {
        release_deck(deck);
        return;
    }
    deck.ending = true;
    deck.activeTime = 0;
    deck.fadeFrom = ma_sound_get_volume(&deck.sound);
    impl->current ^= 1;
}

static void sdl_audio_callback(void* userdata, Uint8* stream, int len) {
    ma_engine* engine = (ma_engine*)userdata;
    ma_uint32 bytesPerFrame = ma_get_bytes_per_frame(ma_format_f32, ma_engine_get_channels(engine));
    ma_uint32 frameCount = (ma_uint32)len / bytesPerFrame;
    ma_engine_read_pcm_frames(engine, stream, frameCount, NULL);
}

static void on_sound_end(void* userData, ma_sound*) {
    static_cast<Voice*>(userData)->finished.store(true);
}

static void release(Voice& v) {
    ma_sound_uninit(&v.sound);
    if (v.lowPass.active)
        ma_lpf_node_uninit(&v.lowPass.node, nullptr);
    v.lowPass.active = false;
    v.lowPass.cutoff = 0.0f;
    v.stopping = false;
    ma_audio_buffer_ref_uninit(&v.ref);
    v.active = false;
    v.finished = false;
    v.generation++;
}

audio::AudioSystem::AudioSystem(): impl(std::make_unique<SysImpl>()) {
    ma_engine_config cfg = ma_engine_config_init();
    cfg.noDevice = MA_TRUE;
    cfg.channels = 2;
    cfg.sampleRate = 48000;
    ma_engine_init(&cfg, &impl->engine);

    ma_sound_group_init(&impl->engine,0,0,&impl->groups[0]);

    for (int i = 1; i < impl->groups.size(); ++i) {
        ma_sound_group_init(&impl->engine,0,&impl->groups[0],&impl->groups[i]);
    }

    SDL_AudioSpec desiredSpec = {};
    desiredSpec.freq = 48000;
    desiredSpec.format = AUDIO_F32;
    desiredSpec.channels = 2;
    desiredSpec.samples = 1024;
    desiredSpec.callback = sdl_audio_callback;
    desiredSpec.userdata = &impl->engine;

    SDL_AudioSpec obtainedSpec;
    deviceId = SDL_OpenAudioDevice(NULL, 0, &desiredSpec, &obtainedSpec, 0);
    SDL_PauseAudioDevice(deviceId, 0);

    for (int i = 1; i < (int)SoundGroup::Count; ++i) {
        ma_sound_group_set_volume(&impl->groups[i],0.5f);
    }
}

static void write_wav_header(std::FILE* file, u32 channels, u32 rate, u32 dataBytes) {
    std::array<byte, 44> h{};
    const auto put = [&](size_t at, u32 value, size_t bytes) {
        for (size_t i = 0; i < bytes; ++i)
            h[at + i] = byte(value >> (8 * i));
    };
    const auto tag = [&](size_t at, const char* text) {
        for (size_t i = 0; i < 4; ++i)
            h[at + i] = byte(text[i]);
    };
    tag(0, "RIFF");
    put(4, 36 + dataBytes, 4);
    tag(8, "WAVE");
    tag(12, "fmt ");
    put(16, 16, 4);
    put(20, 1, 2);
    put(22, channels, 2);
    put(24, rate, 4);
    put(28, rate * channels * 2, 4);
    put(32, channels * 2, 2);
    put(34, 16, 2);
    tag(36, "data");
    put(40, dataBytes, 4);
    std::fseek(file, 0, SEEK_SET);
    std::fwrite(h.data(), 1, h.size(), file);
}

bool audio::AudioSystem::begin_capture(const std::string& path) {
    end_capture();
    captureFile = std::fopen(path.c_str(), "wb");
    if (!captureFile)
        return false;
    captureTime = 0.0;
    captureFrames = 0;
    write_wav_header(captureFile, ma_engine_get_channels(&impl->engine), ma_engine_get_sample_rate(&impl->engine), 0);
    SDL_PauseAudioDevice(deviceId, 1);
    return true;
}

void audio::AudioSystem::capture(double seconds) {
    if (!captureFile)
        return;
    const u32 channels = ma_engine_get_channels(&impl->engine);
    captureTime += seconds;
    const u64 wanted = u64(captureTime * double(ma_engine_get_sample_rate(&impl->engine)));
    const u64 frames = wanted > captureFrames ? wanted - captureFrames : 0;
    captureMix.assign(size_t(frames * channels), 0.0f);
    if (frames > 0)
        ma_engine_read_pcm_frames(&impl->engine, captureMix.data(), frames, nullptr);
    captureSamples.resize(captureMix.size());
    for (size_t i = 0; i < captureMix.size(); ++i)
        captureSamples[i] = i16(std::clamp(captureMix[i], -1.0f, 1.0f) * 32767.0f);
    std::fwrite(captureSamples.data(), sizeof(i16), captureSamples.size(), captureFile);
    captureFrames = std::max(captureFrames, wanted);
}

void audio::AudioSystem::end_capture() {
    if (!captureFile)
        return;
    const u32 channels = ma_engine_get_channels(&impl->engine);
    write_wav_header(captureFile, channels, ma_engine_get_sample_rate(&impl->engine), u32(captureFrames * channels * 2));
    std::fclose(captureFile);
    captureFile = nullptr;
    SDL_PauseAudioDevice(deviceId, 0);
}

audio::AudioSystem::~AudioSystem() {
    end_capture();
    SDL_CloseAudioDevice(deviceId);

    stop_music();

    for (auto& voice : impl->voices) {
        if (voice.active) {
            release(voice);
        }
    }

    for (LowPass& pass : impl->lowPass)
        if (pass.active)
            ma_lpf_node_uninit(&pass.node, nullptr);

    for (auto it = impl->groups.rbegin(); it != impl->groups.rend(); ++it) {
        ma_sound_group_uninit(&*it);
    }

    ma_engine_uninit(&impl->engine);
}

void audio::AudioSystem::set_group_volume(SoundGroup g, float volume) {
    ma_sound_group_set_volume(&impl->groups[(int)g],volume);
}

float audio::AudioSystem::get_group_volume(SoundGroup g) {
    return ma_sound_group_get_volume(&impl->groups[(int)g]);
}

static void apply_low_pass(ma_engine& engine, LowPass& pass, ma_node* source, ma_node* target, float cutoff, u32 order) {
    const u32 channels = ma_engine_get_channels(&engine);
    const u32 rate = ma_engine_get_sample_rate(&engine);
    if (cutoff >= float(rate) * 0.5f)
        cutoff = 0.0f;
    if (pass.cutoff == cutoff)
        return;
    const bool attached = pass.active && pass.cutoff > 0.0f;
    pass.cutoff = cutoff;
    if (cutoff <= 0.0f) {
        ma_node_attach_output_bus(source, 0, target, 0);
        return;
    }
    if (!pass.active) {
        const ma_lpf_node_config cfg = ma_lpf_node_config_init(channels, rate, cutoff, order);
        pass.active = ma_lpf_node_init(ma_engine_get_node_graph(&engine), &cfg, nullptr, &pass.node) == MA_SUCCESS;
        if (pass.active)
            ma_node_attach_output_bus(&pass.node, 0, target, 0);
    } else {
        const ma_lpf_config cfg = ma_lpf_config_init(ma_format_f32, channels, rate, cutoff, order);
        ma_lpf_node_reinit(&cfg, &pass.node);
    }
    if (pass.active && !attached)
        ma_node_attach_output_bus(source, 0, &pass.node, 0);
}

float audio::fade_gain(FadeCurve curve, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    switch (curve) {
        case FadeCurve::Square: return t * t;
        case FadeCurve::SquareRoot: return std::sqrt(t);
        case FadeCurve::Sine: return std::sin(t * math::radians(90.0f));
        default: return t;
    }
}

void audio::AudioSystem::set_low_pass(SoundGroup g, float cutoff) {
    if (g == SoundGroup::Master)
        return;
    SDL_LockAudioDevice(deviceId);
    apply_low_pass(impl->engine, impl->lowPass[(size_t)g], &impl->groups[(size_t)g], &impl->groups[0], cutoff, 2);
    SDL_UnlockAudioDevice(deviceId);
}

static float distance_volume(const audio::PlayParams& p, float distance) {
    const float reference = std::max(p.minDistance, 1e-3f);
    const float reach = std::clamp(distance, reference, std::max(p.maxDistance, reference));
    float volume = reference / (reference + p.rolloff * (reach - reference));
    const float fadeStart = p.maxDistance - p.fadeDistance;
    if (distance >= p.maxDistance)
        return 0.0f;
    if (distance > fadeStart) {
        const float left = 1.0f - (distance - fadeStart) / p.fadeDistance;
        volume *= left * left;
    }
    return volume;
}

static float cone_distance(const audio::ListenerCone& cone, math::vec3 listener, math::vec3 forward, math::vec3 at) {
    const math::vec3 out = at - listener;
    const float length = math::length(out);
    if (length < 1e-4f)
        return cone.innerDistance;
    const float angle = std::acos(std::clamp(math::dot(out / length, forward), -1.0f, 1.0f));
    const float inner = math::radians(cone.innerDegrees);
    const float outer = std::max(math::radians(cone.outerDegrees), inner + 1e-4f);
    const float t = std::clamp((angle - inner) / (outer - inner), 0.0f, 1.0f);
    return cone.innerDistance + (cone.outerDistance - cone.innerDistance) * t;
}

float audio::AudioSystem::heard_volume(const PlayParams& params) const {
    const float cone = params.listenerCone
        ? cone_distance(listenerCone, listenerPosition, listenerForward, params.position) : 1.0f;
    return distance_volume(params, math::length(params.position - listenerPosition) * cone);
}

void audio::AudioSystem::set_listener_focus(math::vec3 lookAt, float blend) {
    listenerFocus = lookAt;
    listenerBlend = blend;
}

audio::SoundHandle audio::AudioSystem::play(ClipHandle handle,PlayParams params) {
    if (handle == invalid_handle)
        return {UINT32_MAX,UINT32_MAX};

    if (handle >= clips.size()) return {};

    int slot = -1, oldestSame = -1, oldest = -1, fading = -1;
    u32 instances = 0;

    for (int i = 0; i < impl->voices.size(); ++i) {
        Voice& v = impl->voices[i];
        if (v.active && v.finished)
            release(v);
        if (!v.active) {
            if (slot == -1)
                slot = i;
            continue;
        }
        if (v.stopping) {
            if (fading == -1 || v.fade < impl->voices[fading].fade)
                fading = i;
            continue;
        }
        const bool same = v.clipIndex == handle;
        instances += same ? 1 : 0;
        if (same && (oldestSame == -1 || v.startOrder < impl->voices[oldestSame].startOrder))
            oldestSame = i;
        if (!ma_sound_is_looping(&v.sound) && (oldest == -1 || v.startOrder < impl->voices[oldest].startOrder))
            oldest = i;
    }

    if (params.maxInstances > 0 && instances >= params.maxInstances)
        slot = oldestSame;
    else if (slot == -1)
        slot = fading != -1 ? fading : oldest;
    if (slot == -1)
        return {UINT32_MAX,UINT32_MAX};
    if (impl->voices[slot].active)
        release(impl->voices[slot]);

    Voice& _voice = impl->voices[slot];
    auto& clip = clips[handle];

    ma_audio_buffer_ref_init(ma_format_s16, clip->channels, clip->pcm.data(), clip->frameCount, &_voice.ref);
    if (clip->hasLoop)
        ma_data_source_set_loop_point_in_pcm_frames(&_voice.ref, clip->loopStart, clip->loopEnd);

    _voice.ref.sampleRate = clip->sampleRate;

    SoundGroup group = params.group;
    params.position = params.position * worldToAudio;

    ma_uint32 flags = 0;
    if (group == SoundGroup::Music || group == SoundGroup::UI || !params.spatial)
        flags |= MA_SOUND_FLAG_NO_SPATIALIZATION;
    ma_sound_init_from_data_source(&impl->engine, &_voice.ref, flags, &impl->groups[(int)group], &_voice.sound);
    ma_sound_set_end_callback(&_voice.sound, on_sound_end, &_voice);
    ma_sound_set_looping(&_voice.sound, clip->hasLoop || params.force_loop);
    ma_sound_set_attenuation_model(&_voice.sound, ma_attenuation_model_inverse);
    ma_sound_set_rolloff(&_voice.sound, 0.0f);
    ma_sound_set_doppler_factor(&_voice.sound, 0.0f);
    ma_sound_set_position(&_voice.sound,params.position.x,params.position.y,params.position.z);
    ma_sound_set_pitch(&_voice.sound,params.pitch);
    _voice.spatial = (flags & MA_SOUND_FLAG_NO_SPATIALIZATION) == 0;
    _voice.params = params;
    ma_sound_set_volume(&_voice.sound, params.volume * (_voice.spatial ? heard_volume(params) : 1.0f));

    _voice.active = true;
    _voice.finished = false;
    _voice.startOrder = impl->nextStartOrder++;
    _voice.clipIndex = handle;

    if (params.startAt > 0.0f && clip->frameCount > 0)
    {
        const u64 frame = u64(double(params.startAt) * double(clip->sampleRate));
        ma_sound_seek_to_pcm_frame(&_voice.sound, frame % u64(clip->frameCount));
    }

    _voice.stopping = false;
    _voice.fade = params.fadeIn > 0.0f ? 0.0f : 1.0f;
    _voice.fadeStep = params.fadeIn > 0.0f ? 1.0f / params.fadeIn : 0.0f;
    if (params.fadeIn > 0.0f)
        ma_sound_set_fade_in_pcm_frames(&_voice.sound, 0.0f, 0.0f, 0);
    if (params.lowPass > 0.0f) {
        SDL_LockAudioDevice(deviceId);
        apply_low_pass(impl->engine, _voice.lowPass, &_voice.sound, &impl->groups[(int)group], params.lowPass, 1);
        SDL_UnlockAudioDevice(deviceId);
    }

    ma_sound_start(&_voice.sound);

    return {(u32)slot, _voice.generation};
}

void audio::AudioSystem::stop(SoundHandle h) {
    if (h.index >= impl->voices.size()) return;
    auto& v = impl->voices[h.index];
    if (!v.active || v.stopping || v.generation != h.generation) return;
    if (v.params.fadeOut <= 0.0f || v.finished) {
        release(v);
        return;
    }
    v.stopping = true;
    v.fadeStep = -v.fade / v.params.fadeOut;
}

void audio::AudioSystem::set_sound_volume(SoundHandle h, float volume) {
    if (!sound_playing(h)) return;
    Voice& v = impl->voices[h.index];
    v.params.volume = volume;
    ma_sound_set_volume(&v.sound, volume * (v.spatial ? heard_volume(v.params) : 1.0f));
}

void audio::AudioSystem::set_sound_pitch(SoundHandle h, float pitch) {
    if (!sound_playing(h)) return;
    Voice& v = impl->voices[h.index];
    v.params.pitch = pitch;
    ma_sound_set_pitch(&v.sound, pitch);
}

void audio::AudioSystem::set_sound_low_pass(SoundHandle h, float cutoff) {
    if (!sound_playing(h)) return;
    Voice& v = impl->voices[h.index];
    if (v.params.lowPass == cutoff) return;
    v.params.lowPass = cutoff;
    SDL_LockAudioDevice(deviceId);
    apply_low_pass(impl->engine, v.lowPass, &v.sound, &impl->groups[(int)v.params.group], cutoff, 1);
    SDL_UnlockAudioDevice(deviceId);
}

void audio::AudioSystem::set_sound_position(SoundHandle h, math::vec3 position) {
    if (h.index >= impl->voices.size()) return;
    auto& v = impl->voices[h.index];
    if (!v.active || v.generation != h.generation) return;

    position = position * worldToAudio;

    v.params.position = position;
    ma_sound_set_position(&v.sound, position.x,position.y,position.z);
}

bool audio::AudioSystem::sound_playing(SoundHandle h) const {
    if (h.index >= impl->voices.size()) return false;
    const auto& v = impl->voices[h.index];
    return v.active && !v.finished && !v.stopping && v.generation == h.generation;
}

bool audio::AudioSystem::sound_looping(SoundHandle h) const {
    return sound_playing(h) && ma_sound_is_looping(&impl->voices[h.index].sound);
}

float audio::AudioSystem::sound_cursor(SoundHandle h) const {
    if (!sound_playing(h)) return 0.0f;
    auto& v = impl->voices[h.index];
    if (v.clipIndex >= clips.size() || clips[v.clipIndex]->sampleRate == 0) return 0.0f;
    ma_uint64 frames = 0;
    ma_sound_get_cursor_in_pcm_frames(&v.sound, &frames);
    return float(double(frames) / double(clips[v.clipIndex]->sampleRate));
}

const audio::SoundClip* audio::AudioSystem::clip(ClipHandle handle) const {
    return handle < clips.size() ? clips[handle].get() : nullptr;
}

u64 audio::AudioSystem::music_cursor() const {
    if (!impl->music().active) return 0;
    ma_uint64 frames = 0;
    ma_sound_get_cursor_in_pcm_frames(&impl->music().sound, &frames);
    return frames;
}

void audio::AudioSystem::set_music_decoder(MusicDecoder decoder) {
    musicDecoder = std::move(decoder);
}

bool audio::AudioSystem::play_music(std::span<const byte> file, bool fadeIn) {
    return play_music(file, MusicPlayParams{.fadeIn = fadeIn});
}

bool audio::AudioSystem::play_music(std::unique_ptr<MusicStream> decoded, bool fadeIn) {
    return play_music(std::move(decoded), MusicPlayParams{.fadeIn = fadeIn});
}

bool audio::AudioSystem::play_music(std::span<const byte> file, const MusicPlayParams& params) {
    stop_music(!params.cutPrevious);
    if (!musicDecoder)
        return false;
    std::unique_ptr<MusicStream> decoded = musicDecoder(file);
    return decoded && play_music(std::move(decoded), params);
}

bool audio::AudioSystem::play_music(std::unique_ptr<MusicStream> decoded, const MusicPlayParams& params) {
    if (!decoded)
        return false;
    const MusicFormat format = decoded->format();
    if (format.channels == 0 || format.sampleRate == 0)
        return false;

    stop_music(!params.cutPrevious);

    auto stream = std::make_unique<MusicSource>();
    stream->stream = std::move(decoded);
    ma_data_source_config cfg = ma_data_source_config_init();
    cfg.vtable = &g_musicVtable;
    if (ma_data_source_init(&cfg, &stream->base) != MA_SUCCESS)
        return false;
    if (format.looped)
        ma_data_source_set_loop_point_in_pcm_frames(&stream->base, format.loopStart, format.frameCount);

    MusicDeck& deck = impl->music();
    if (ma_sound_init_from_data_source(&impl->engine, &stream->base, MA_SOUND_FLAG_NO_SPATIALIZATION,
                                       &impl->groups[(int)SoundGroup::Music], &deck.sound) != MA_SUCCESS) {
        ma_data_source_uninit(&stream->base);
        return false;
    }

    ma_sound_set_looping(&deck.sound, format.looped);
    deck.stream = std::move(stream);
    deck.active = true;
    deck.activeTime = 0;
    deck.fadeInTime = !params.fadeIn ? 0.0f : params.fadeInTime >= 0.0f ? params.fadeInTime : musicFadingTime;
    deck.fadeOutTime = params.fadeOutTime;
    deck.targetVolume = params.volume;
    deck.ending = false;

    ma_sound_set_volume(&deck.sound, deck.fadeInTime > 0.0f ? 0.0f : params.volume);
    ma_sound_set_pitch(&deck.sound, params.pitch);
    if (params.startFrame > 0)
        ma_sound_seek_to_pcm_frame(&deck.sound, params.startFrame);
    ma_sound_start(&deck.sound);
    return true;
}

void audio::AudioSystem::set_music_params(float volume, float pitch) {
    if (!impl->music().active)
        return;
    impl->music().targetVolume = volume;
    ma_sound_set_pitch(&impl->music().sound, pitch);
}

bool audio::AudioSystem::music_playing() const {
    return impl->music().active;
}

u64 audio::AudioSystem::music_length() const {
    return impl->music().active ? impl->music().stream->stream->format().frameCount : 0;
}

u32 audio::AudioSystem::music_sample_rate() const {
    return impl->music().active ? impl->music().stream->stream->format().sampleRate : 0;
}

void audio::AudioSystem::seek_music(u64 frame) {
    if (impl->music().active)
        ma_sound_seek_to_pcm_frame(&impl->music().sound, frame);
}

audio::ClipHandle audio::AudioSystem::load_clip(SoundClip clip) {
    clips.push_back(std::make_unique<SoundClip>(std::move(clip)));
    return (ClipHandle)(clips.size() - 1);
}

void audio::AudioSystem::update_fades(float dt) {
    if (dt <= 0.0f)
        return;
    const u64 frames = std::max<u64>(u64(double(dt) * ma_engine_get_sample_rate(&impl->engine)), 1);
    for (Voice& voice : impl->voices) {
        if (!voice.active || voice.fadeStep == 0.0f)
            continue;
        if (voice.stopping && voice.fade <= 0.0f) {
            release(voice);
            continue;
        }
        const float from = fade_gain(voice.params.fadeCurve, voice.fade);
        voice.fade = std::clamp(voice.fade + voice.fadeStep * dt, 0.0f, 1.0f);
        ma_sound_set_fade_in_pcm_frames(&voice.sound, from, fade_gain(voice.params.fadeCurve, voice.fade), frames);
        if (!voice.stopping && voice.fade >= 1.0f)
            voice.fadeStep = 0.0f;
    }
}

void audio::AudioSystem::update(Engine& engine, float dt) {
    MusicDeck& music = impl->music();
    if (music.active) {
        music.activeTime += dt;
        ma_sound_set_volume(&music.sound, music.targetVolume * std::min(music.activeTime / std::max(music.fadeInTime, 1e-3f), 1.0f));
    }

    MusicDeck& ending = impl->ending();
    if (ending.active) {
        ending.activeTime += dt;
        const float fade = std::max(ending.fadeOutTime >= 0.0f ? ending.fadeOutTime : musicFadingTime, 1e-3f);
        if (ending.activeTime < fade)
            ma_sound_set_volume(&ending.sound, ending.fadeFrom * (1.0f - ending.activeTime / fade));
        else
            release_deck(ending);
    }
    for (auto& voice : impl->voices) {
        if (voice.active && voice.finished) {
            release(voice);
        }
    }
    update_fades(dt);

    if (impl->music().active && !impl->music().stream->stream->format().looped && ma_sound_at_end(&impl->music().sound))
        stop_music();

    auto pos = engine.renderer().camera().position.to_v3();
    if (listenerFocus)
        pos = pos + (*listenerFocus - pos) * listenerBlend;
    listenerFocus.reset();
    pos = pos * worldToAudio;
    auto view = engine.renderer().camera().view;

    auto fwd = math::vec3{-view[0][2], -view[1][2], -view[2][2]};

    ma_engine_listener_set_position(&impl->engine, 0, pos.x,pos.y,pos.z);
    ma_engine_listener_set_direction(&impl->engine, 0, fwd.x,fwd.y,fwd.z);
    ma_engine_listener_set_world_up(&impl->engine, 0, 0, 1, 0);

    listenerPosition = pos;
    listenerForward = math::length(fwd) > 1e-4f ? math::normalize(fwd) : math::vec3{0.0f, 0.0f, -1.0f};
    for (Voice& voice : impl->voices)
        if (voice.active && voice.spatial)
            ma_sound_set_volume(&voice.sound, voice.params.volume * heard_volume(voice.params));
}

void audio::scene::update_emitters(ecs::World &world, AudioSystem &system) {
    world.view<::scene::Transform, AudioEmitter>().each(
    [&](ecs::Entity e, ::scene::Transform& wt, AudioEmitter& s)
    {
        system.set_sound_position(s.handle, wt.position);
    });
}
