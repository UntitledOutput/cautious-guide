#include "input/pad_motion.hpp"

#include "math/quaternion.hpp"

#include <algorithm>
#include <cmath>

using namespace input;

void PadMotion::Spread::add(math::vec3 v)
{
    for (int i = 0; i < 3; ++i)
    {
        low[i] = samples ? std::min(low[i], v[i]) : v[i];
        high[i] = samples ? std::max(high[i], v[i]) : v[i];
    }
    sum += v;
    ++samples;
}

float PadMotion::Spread::most() const
{
    const math::vec3 wide = high - low;
    return std::max({wide.x, wide.y, wide.z});
}

float PadMotion::since(u64& last, u64 now, bool& seen)
{
    constexpr u64 longest = 100000;
    const u64 passed = seen && now > last ? now - last : 0;
    last = now;
    seen = true;
    return passed > longest ? 0.0f : float(passed) * 1e-6f;
}

void PadMotion::watch_rest(math::vec3 radians, float seconds)
{
    constexpr float still_turning = 0.02f, still_pushing = 0.3f, most_drift = 0.05f, long_enough = 1.0f;
    gyroRest.add(radians);
    restTime += seconds;
    const bool moved = gyroRest.most() > still_turning || accelRest.most() > still_pushing;
    if (!moved && restTime < long_enough)
        return;
    const math::vec3 mean = gyroRest.sum / float(gyroRest.samples);
    if (!moved && math::length(mean) < most_drift)
        drift = mean;
    gyroRest = accelRest = {};
    restTime = 0.0f;
}

void PadMotion::add_gyro(math::vec3 radians, u64 microseconds)
{
    const float seconds = since(gyroTime, microseconds, gyroSeen);
    watch_rest(radians, seconds);
    turning = radians - drift;
    const float speed = math::length(turning);
    if (!accelSeen || seconds <= 0.0f || speed <= 0.0f)
        return;
    turnedAngle += math::dot(turning, upward) * seconds;
    upward = math::normalize(math::rotate(math::angle_axis(-speed * seconds, turning / speed), upward));
}

void PadMotion::add_accel(math::vec3 metres, u64 microseconds)
{
    constexpr float gravity = 9.80665f, settle_time = 0.8f, first_time = 0.02f, trusted = 0.3f;
    const bool first = !accelSeen;
    const float seconds = since(accelTime, microseconds, accelSeen);
    const float strength = math::length(metres);
    accelRest.add(metres);
    if (strength < 1e-3f)
        return;
    const math::vec3 seen = metres / strength;
    if (first)
    {
        upward = seen;
        return;
    }
    age += seconds;
    const float trust = std::max(1.0f - std::abs(strength / gravity - 1.0f) / trusted, 0.0f);
    const float share = 1.0f - std::exp(-seconds * trust / std::clamp(age, first_time, settle_time));
    const math::vec3 mixed = upward + (seen - upward) * share;
    if (math::length(mixed) > 1e-3f)
        upward = math::normalize(mixed);
}
