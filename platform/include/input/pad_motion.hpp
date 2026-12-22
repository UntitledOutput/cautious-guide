#pragma once
#include "core/types.hpp"
#include "math/vector.hpp"

namespace input
{
    class PadMotion
    {
    public:
        void begin_frame() { turnedAngle = 0.0f; }

        void add_gyro(math::vec3 radians, u64 microseconds);
        void add_accel(math::vec3 metres, u64 microseconds);

        void clear() { *this = {}; }

        bool active() const { return accelSeen && gyroSeen; }

        math::vec3 up() const { return upward; }

        math::vec3 rate() const { return turning; }

        float turned() const { return turnedAngle; }

    private:
        struct Spread
        {
            math::vec3 low{}, high{}, sum{};
            u32 samples = 0;

            void add(math::vec3 v);
            float most() const;
        };

        static float since(u64& last, u64 now, bool& seen);
        void watch_rest(math::vec3 radians, float seconds);

        math::vec3 upward{0.0f, 1.0f, 0.0f};
        math::vec3 turning{};
        math::vec3 drift{};
        float turnedAngle = 0.0f;
        float age = 0.0f;
        float restTime = 0.0f;
        Spread gyroRest, accelRest;
        u64 gyroTime = 0, accelTime = 0;
        bool gyroSeen = false, accelSeen = false;
    };
}
