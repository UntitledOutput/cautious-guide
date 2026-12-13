#include "graphics/model_data.hpp"
#include "math/math.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <utility>
#include <vector>

using namespace graphics;

namespace
{
    void add_quad(ModelData& data, math::vec3 origin, math::vec3 u, math::vec3 v)
    {
        MeshData mesh;
        mesh.positions = {origin, origin + u, origin + u + v, origin + v};
        mesh.normals.assign(4, math::normalize(math::cross(u, v)));
        mesh.uvs[1] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}};
        mesh.indices = {0, 1, 2, 0, 2, 3};
        data.meshes.push_back(std::move(mesh));
    }

    ModelData stage()
    {
        ModelData data;
        data.materials.resize(1);
        data.materials[0].params["wall_paintable"] = 1;
        add_quad(data, {-50.0f, 0.0f, -50.0f}, {0.0f, 0.0f, 100.0f}, {100.0f, 0.0f, 0.0f});
        add_quad(data, {-50.0f, 40.0f, -50.0f}, {0.0f, 0.0f, 100.0f}, {100.0f, 0.0f, 0.0f});
        add_quad(data, {-50.0f, 0.0f, -50.0f}, {100.0f, 0.0f, 0.0f}, {0.0f, 40.0f, 0.0f});
        add_quad(data, {-50.0f, 0.0f, 50.0f}, {100.0f, 0.0f, 0.0f}, {0.0f, 40.0f, 0.0f});
        return data;
    }

    template <class F>
    void each_covered(const MeshData& mesh, int size, F&& texel)
    {
        const auto& uv = mesh.uvs[paint_uv_set];
        for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3)
        {
            const math::vec2 a = uv[mesh.indices[t]] * float(size), b = uv[mesh.indices[t + 1]] * float(size);
            const math::vec2 c = uv[mesh.indices[t + 2]] * float(size);
            const float turn = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
            for (int y = int(std::min({a.y, b.y, c.y})); y <= int(std::max({a.y, b.y, c.y})); ++y)
                for (int x = int(std::min({a.x, b.x, c.x})); x <= int(std::max({a.x, b.x, c.x})); ++x)
                {
                    const float px = float(x) + 0.5f, py = float(y) + 0.5f;
                    const float u = ((px - a.x) * (c.y - a.y) - (c.x - a.x) * (py - a.y)) / turn;
                    const float v = ((b.x - a.x) * (py - a.y) - (px - a.x) * (b.y - a.y)) / turn;
                    if (u > 1e-3f && v > 1e-3f && u + v < 1.0f - 1e-3f)
                        texel(x, y);
                }
        }
    }
}

TEST_CASE("paint layout: surfaces above each other never share a texel")
{
    ModelData data = stage();
    const PaintLayout layout = generate_paint_uvs(data, 0.8f);
    REQUIRE(layout.size > 0);
    std::set<std::pair<int, int>> taken;
    for (const MeshData& mesh : data.meshes)
    {
        std::set<std::pair<int, int>> own;
        each_covered(mesh, layout.size, [&](int x, int y) { own.insert({x, y}); });
        CHECK(own.size() > 1000);
        for (const auto& texel : own)
            CHECK(taken.insert(texel).second);
    }
}

TEST_CASE("paint layout: every surface gets the asked sharpness")
{
    ModelData data = stage();
    const PaintLayout layout = generate_paint_uvs(data, 0.8f);
    CHECK(layout.texelsPerUnit == doctest::Approx(0.8f));
    for (const MeshData& mesh : data.meshes)
        for (size_t i = 0; i < mesh.indices.size(); i += 3)
        {
            const math::vec2 d = (mesh.uvs[paint_uv_set][mesh.indices[i + 1]] -
                                  mesh.uvs[paint_uv_set][mesh.indices[i]]) * float(layout.size);
            const float world = math::length(mesh.positions[mesh.indices[i + 1]] - mesh.positions[mesh.indices[i]]);
            CHECK(std::hypot(d.x, d.y) / world == doctest::Approx(0.8f).epsilon(0.01));
        }
}

TEST_CASE("paint layout: too large a stage loses sharpness instead of failing")
{
    ModelData data = stage();
    const PaintLayout layout = generate_paint_uvs(data, 0.8f, 128);
    CHECK(layout.size <= 128);
    CHECK(layout.size > 0);
    CHECK(layout.texelsPerUnit < 0.8f);
}

TEST_CASE("paint layout: rims lie outside the surfaces and on their planes")
{
    ModelData data = stage();
    const PaintLayout layout = generate_paint_uvs(data, 0.8f);
    REQUIRE(!layout.rims.empty());
    for (const MeshData& rim : layout.rims)
        for (size_t i = 0; i < rim.positions.size(); ++i)
        {
            CHECK(rim.uvs[1][i].x >= 0.0f);
            CHECK(rim.uvs[1][i].y >= 0.0f);
            CHECK(rim.uvs[1][i].x <= 1.0f);
            CHECK(rim.uvs[1][i].y <= 1.0f);
            const float y = rim.positions[i].y, z = rim.positions[i].z;
            const bool level = std::fabs(y) < 0.01f || std::fabs(y - 40.0f) < 0.01f;
            CHECK((level || std::fabs(std::fabs(z) - 50.0f) < 0.01f));
        }
}
