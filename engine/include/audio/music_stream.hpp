#pragma once

#include <functional>
#include <memory>
#include <span>

#include "core/types.hpp"

namespace audio {

    struct MusicFormat {
        u32 channels = 0;
        u32 sampleRate = 0;
        u64 frameCount = 0;
        bool looped = false;
        u64 loopStart = 0;
    };

    class MusicStream {
    public:
        virtual ~MusicStream() = default;

        virtual const MusicFormat& format() const = 0;
        virtual u64 read(i16* out, u64 frames) = 0;
        virtual bool seek(u64 frame) = 0;
        virtual u64 cursor() const = 0;
    };

    using MusicDecoder = std::function<std::unique_ptr<MusicStream>(std::span<const byte>)>;

}
