#include "math/matrix.hpp"

#include "math/math.hpp"
#include "math/quaternion.hpp"
#include "math/vector.hpp"

#include <cmath>
#include <cstdlib>

namespace math
{
    mat4 translate(vec3 t)
    {
        mat4 r = mat4::identity();
        r[3] = {t.x, t.y, t.z, 1.0f};
        return r;
    }

    mat4 scale(vec3 s)
    {
        mat4 r = mat4::identity();
        r[0].x = s.x;
        r[1].y = s.y;
        r[2].z = s.z;
        return r;
    }

    mat4 perspective(float fov_y, float aspect, float z_near, float z_far)
    {
        float f = 1.0f / std::tan(fov_y * 0.5f);
        mat4 r{};
        r[0].x = f / aspect;
        r[1].y = f;
        r[2].z = (z_far + z_near) / (z_near - z_far);
        r[2].w = -1.0f;
        r[3].z = 2.0f * z_far * z_near / (z_near - z_far);
        return r;
    }

    mat4 look_at(vec3 eye, vec3 target, vec3 up)
    {
        vec3 f = normalize(target - eye);
        vec3 s = normalize(cross(f, up));
        vec3 u = cross(s, f);

        mat4 r = mat4::identity();
        r[0] = {s.x, u.x, -f.x, 0.0f};
        r[1] = {s.y, u.y, -f.y, 0.0f};
        r[2] = {s.z, u.z, -f.z, 0.0f};
        r[3] = {-dot(s, eye), -dot(u, eye), dot(f, eye), 1.0f};
        return r;
    }

    mat4 inverse(const mat4& m)
    {
        mat4 a = m;
        mat4 r = mat4::identity();

        for (int col = 0; col < 4; ++col)
        {
            int pivot = col;
            for (int row = col + 1; row < 4; ++row)
                if (std::abs(a[col][row]) > std::abs(a[col][pivot]))
                    pivot = row;

            if (std::abs(a[col][pivot]) < 1e-12f)
                return mat4::identity();

            if (pivot != col)
                for (int k = 0; k < 4; ++k)
                {
                    std::swap(a[k][col], a[k][pivot]);
                    std::swap(r[k][col], r[k][pivot]);
                }

            const float inv = 1.0f / a[col][col];
            for (int k = 0; k < 4; ++k)
            {
                a[k][col] *= inv;
                r[k][col] *= inv;
            }

            for (int row = 0; row < 4; ++row)
            {
                if (row == col)
                    continue;
                const float f = a[col][row];
                for (int k = 0; k < 4; ++k)
                {
                    a[k][row] -= f * a[k][col];
                    r[k][row] -= f * r[k][col];
                }
            }
        }

        return r;
    }

    mat4 inverse_affine(const mat4& m)
    {
        mat4 r = mat4::identity();
        for (int col = 0; col < 3; ++col)
            for (int row = 0; row < 3; ++row)
                r[col][row] = m[row][col];

        vec3 t{m[3].x, m[3].y, m[3].z};
        vec3 rt = transform_dir(r, t);
        r[3] = {-rt.x, -rt.y, -rt.z, 1.0f};
        return r;
    }

    mat4 rotate(vec3 axis, float radians) { return to_mat4(angle_axis(radians, normalize(axis))); }

    mat4 ortho(float left, float right, float bottom, float top, float z_near, float z_far)
    {
        mat4 r = mat4::identity();
        r[0].x = 2.0f / (right - left);
        r[1].y = 2.0f / (top - bottom);
        r[2].z = -2.0f / (z_far - z_near);
        r[3] = {-(right + left) / (right - left), -(top + bottom) / (top - bottom),
                -(z_far + z_near) / (z_far - z_near), 1.0f};
        return r;
    }
}
