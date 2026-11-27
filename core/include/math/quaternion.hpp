#pragma once
#include "math/matrix.hpp"
#include "math/vector.hpp"

#include <cmath>

namespace math
{
    struct quat
    {
        float x, y, z, w;

        static constexpr quat identity() { return {0, 0, 0, 1}; }
    };

    constexpr quat operator*(quat a, quat b)
    {
        return {
            a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
            a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
            a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
        };
    }

    constexpr quat conjugate(quat q) { return {-q.x, -q.y, -q.z, q.w}; }

    constexpr float dot(quat a, quat b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }

    inline quat normalize(quat q)
    {
        float inv = 1.0f / std::sqrt(dot(q, q));
        return {q.x * inv, q.y * inv, q.z * inv, q.w * inv};
    }

    constexpr vec3 rotate(quat q, vec3 v)
    {
        vec3 u{q.x, q.y, q.z};
        vec3 t = cross(u, v) * 2.0f;
        return v + t * q.w + cross(u, t);
    }

    inline quat angle_axis(float radians, vec3 axis)
    {
        float s = std::sin(radians * 0.5f);
        return {axis.x * s, axis.y * s, axis.z * s, std::cos(radians * 0.5f)};
    }

    quat from_to(vec3 from, vec3 to);
    quat look_rotation(vec3 forward, vec3 up);
    quat slerp(quat a, quat b, float t);
    quat nlerp(quat a, quat b, float t);
    mat4 to_mat4(quat q);
    quat from_mat4(const mat4& m);
    quat from_euler(vec3 radians);
    vec3 to_euler(quat q);

    inline float radians(float deg) { return deg * 0.017453292519943295f; }

    inline float degrees(float rad) { return rad * 57.29577951308232f; }

    inline math::quat rotation(const math::mat4& m)
    {
        const math::vec3 s = math::scale(m);
        math::mat4 r = m;
        r[0] = r[0] * (1.0f / s.x);
        r[1] = r[1] * (1.0f / s.y);
        r[2] = r[2] * (1.0f / s.z);
        return math::normalize(math::from_mat4(r));
    }
}
