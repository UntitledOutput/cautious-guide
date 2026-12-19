#include "graphics/model_data.hpp"

#include "core/types.hpp"
#include "math/math.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
#include <span>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace graphics
{
    namespace
    {
        constexpr float layout_extent = 1000.0f;
        constexpr float slope_cos = 0.0175f;
        constexpr float weld_step = 1.0f / 64.0f;
        constexpr float same_layer = 0.25f;
        constexpr int rim_texels = 2;
        constexpr float rim_out = 1.75f, rim_along = 1.0f;
        constexpr int size_step = 64;
        constexpr int first_split = 1024;
        constexpr float split_gain = 0.9f;
        constexpr int split_tries = 8;
        constexpr int outside = -1;

        struct Triangle
        {
            u32 mesh = 0;
            u32 index = 0;
            int facing = 4;
            std::array<u32, 3> corner{};
            std::array<math::vec2, 3> at{};
            std::array<float, 3> depth{};
        };

        struct Box
        {
            math::vec2 lo{std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
            math::vec2 hi{-std::numeric_limits<float>::max(), -std::numeric_limits<float>::max()};

            void add(math::vec2 p)
            {
                lo = {std::min(lo.x, p.x), std::min(lo.y, p.y)};
                hi = {std::max(hi.x, p.x), std::max(hi.y, p.y)};
            }

            int left() const { return int(std::floor(lo.x)) - rim_texels; }
            int top() const { return int(std::floor(lo.y)) - rim_texels; }
            int width() const { return int(std::ceil(hi.x)) + rim_texels - left(); }
            int height() const { return int(std::ceil(hi.y)) + rim_texels - top(); }
            float cost() const { return float(width()) * float(height()); }
        };

        struct Chart
        {
            std::vector<u32> triangles;
            Box box;
            int x = 0, y = 0;
        };

        bool material_flag(const ModelData& data, const MeshData& mesh, const char* name, bool fallback)
        {
            if (mesh.material >= data.materials.size())
                return fallback;
            const auto& params = data.materials[mesh.material].params;
            const auto it = params.find(name);
            const int* v = it != params.end() ? std::get_if<int>(&it->second) : nullptr;
            return v ? *v != 0 : fallback;
        }

        int facing_of(math::vec3 n)
        {
            const float ax = std::fabs(n.x), ay = std::fabs(n.y), az = std::fabs(n.z);
            if (ay >= ax && ay >= az)
                return n.y >= 0.0f ? 4 : 5;
            if (ax >= az)
                return n.x >= 0.0f ? 0 : 1;
            return n.z >= 0.0f ? 2 : 3;
        }

        math::vec2 project(math::vec3 p, int facing)
        {
            if (facing >= 4)
                return {p.x, p.z};
            return facing < 2 ? math::vec2{p.z, p.y} : math::vec2{p.x, p.y};
        }

        float depth_of(math::vec3 p, int facing) { return facing >= 4 ? p.y : facing < 2 ? p.x : p.z; }

        float turn_of(const std::array<math::vec2, 3>& at)
        {
            return (at[1].x - at[0].x) * (at[2].y - at[0].y) - (at[2].x - at[0].x) * (at[1].y - at[0].y);
        }

        template <class F>
        void each_texel(const Triangle& t, F&& texel)
        {
            const float area = turn_of(t.at);
            if (std::fabs(area) < 1e-6f)
                return;
            const auto [a, b, c] = t.at;
            const int x0 = int(std::ceil(std::min({a.x, b.x, c.x}) - 0.5f));
            const int x1 = int(std::floor(std::max({a.x, b.x, c.x}) - 0.5f));
            const int y0 = int(std::ceil(std::min({a.y, b.y, c.y}) - 0.5f));
            const int y1 = int(std::floor(std::max({a.y, b.y, c.y}) - 0.5f));
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x)
                {
                    const float px = float(x) + 0.5f, py = float(y) + 0.5f;
                    const float u = ((px - a.x) * (c.y - a.y) - (c.x - a.x) * (py - a.y)) / area;
                    const float v = ((b.x - a.x) * (py - a.y) - (px - a.x) * (b.y - a.y)) / area;
                    if (u >= 0.0f && v >= 0.0f && u + v <= 1.0f)
                        texel(x, y, t.depth[0] + u * (t.depth[1] - t.depth[0]) + v * (t.depth[2] - t.depth[0]));
                }
        }

        class Layer
        {
        public:
            void clear() { ++stamp; }

            bool add(const Triangle& t)
            {
                bool clash = false;
                each_texel(t,
                           [&](int x, int y, float depth)
                           {
                               const size_t i = cell(x, y);
                               clash = clash || (used[i] == stamp && std::fabs(at[i] - depth) > same_layer);
                           });
                if (clash)
                    return false;
                each_texel(t,
                           [&](int x, int y, float depth)
                           {
                               const size_t i = cell(x, y);
                               used[i] = stamp;
                               at[i] = depth;
                           });
                return true;
            }

        private:
            static constexpr int side = 4096;

            static size_t cell(int x, int y) { return size_t(y & (side - 1)) * side + size_t(x & (side - 1)); }

            std::vector<u32> used = std::vector<u32>(size_t(side) * side, 0);
            std::vector<float> at = std::vector<float>(size_t(side) * side, 0.0f);
            u32 stamp = 0;
        };

        u64 edge_key(u32 a, u32 b) { return u64(std::min(a, b)) << 32 | std::max(a, b); }

        std::vector<Triangle> paintable_triangles(const ModelData& data, float density)
        {
            std::vector<Triangle> out;
            std::unordered_map<u64, u32> welded;
            const auto weld = [&](math::vec3 p)
            {
                const auto q = [](float v) { return u64(std::llround(v / weld_step)) & 0x1FFFFFu; };
                return welded.try_emplace(q(p.x) << 42 | q(p.y) << 21 | q(p.z), u32(welded.size())).first->second;
            };
            for (size_t mi = 0; mi < data.meshes.size(); ++mi)
            {
                const MeshData& mesh = data.meshes[mi];
                if (mesh.uvs[1].size() != mesh.positions.size())
                    continue;
                const bool wall = material_flag(data, mesh, "wall_paintable", false);
                const bool floorToo = material_flag(data, mesh, "floor_paintable", true);
                const bool floor = wall || floorToo;
                for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3)
                {
                    const std::array<math::vec3, 3> p{mesh.positions[mesh.indices[t]],
                                                      mesh.positions[mesh.indices[t + 1]],
                                                      mesh.positions[mesh.indices[t + 2]]};
                    const math::vec3 centre = (p[0] + p[1] + p[2]) * (1.0f / 3.0f);
                    if (std::fabs(centre.x) > layout_extent || std::fabs(centre.z) > layout_extent)
                        continue;
                    const math::vec3 up = math::cross(p[1] - p[0], p[2] - p[0]);
                    const int facing = facing_of(up);
                    const bool slope = facing < 4 && up.y > slope_cos * math::length(up);
                    if ((facing == 5 && (!wall || floorToo)) || (facing < 4 && !wall && !(slope && floor)) ||
                        (facing == 4 && !floor))
                        continue;
                    Triangle tri{.mesh = u32(mi), .index = u32(t / 3), .facing = facing};
                    for (size_t k = 0; k < 3; ++k)
                    {
                        tri.corner[k] = weld(p[k]);
                        tri.at[k] = project(p[k], facing) * density;
                        tri.depth[k] = depth_of(p[k], facing);
                    }
                    out.push_back(tri);
                }
            }
            return out;
        }

        std::vector<std::vector<u32>> connected_layers(const std::vector<Triangle>& tris)
        {
            std::unordered_map<u64, std::vector<u32>> byEdge;
            byEdge.reserve(tris.size() * 2);
            for (u32 t = 0; t < tris.size(); ++t)
                for (size_t k = 0; k < 3; ++k)
                    byEdge[edge_key(tris[t].corner[k], tris[t].corner[(k + 1) % 3])].push_back(t);

            std::vector<std::vector<u32>> out;
            std::vector<bool> placed(tris.size(), false);
            std::vector<u32> tried(tris.size(), 0);
            u32 round = 0;
            Layer layer;
            for (u32 first = 0; first < tris.size(); ++first)
            {
                if (placed[first])
                    continue;
                ++round;
                layer.clear();
                std::vector<u32> chart, open{first};
                tried[first] = round;
                for (size_t next = 0; next < open.size(); ++next)
                {
                    const u32 t = open[next];
                    if (!layer.add(tris[t]))
                        continue;
                    placed[t] = true;
                    chart.push_back(t);
                    for (size_t k = 0; k < 3; ++k)
                        for (const u32 other : byEdge[edge_key(tris[t].corner[k], tris[t].corner[(k + 1) % 3])])
                            if (!placed[other] && tried[other] != round && tris[other].facing == tris[t].facing)
                            {
                                tried[other] = round;
                                open.push_back(other);
                            }
                }
                out.push_back(std::move(chart));
            }
            return out;
        }

        Box box_of(const std::vector<Triangle>& tris, std::span<const u32> list)
        {
            Box box;
            for (const u32 t : list)
                for (const math::vec2& p : tris[t].at)
                    box.add(p);
            return box;
        }

        void split_chart(const std::vector<Triangle>& tris, std::vector<u32> list, std::vector<Chart>& out)
        {
            const Box box = box_of(tris, list);
            if (list.size() > 1 && box.cost() > float(first_split))
            {
                float best = box.cost() * split_gain;
                std::vector<u32> low, high, bestLow, bestHigh;
                for (int axis = 0; axis < 2; ++axis)
                    for (int i = 1; i < split_tries; ++i)
                    {
                        const float share = float(i) / float(split_tries);
                        const float cut = axis == 0 ? box.lo.x + (box.hi.x - box.lo.x) * share
                                                    : box.lo.y + (box.hi.y - box.lo.y) * share;
                        low.clear();
                        high.clear();
                        for (const u32 t : list)
                        {
                            const auto& at = tris[t].at;
                            const float middle = axis == 0 ? (at[0].x + at[1].x + at[2].x) / 3.0f
                                                           : (at[0].y + at[1].y + at[2].y) / 3.0f;
                            (middle < cut ? low : high).push_back(t);
                        }
                        if (low.empty() || high.empty())
                            continue;
                        const float cost = box_of(tris, low).cost() + box_of(tris, high).cost();
                        if (cost >= best)
                            continue;
                        best = cost;
                        bestLow = low;
                        bestHigh = high;
                    }
                if (!bestLow.empty())
                {
                    split_chart(tris, std::move(bestLow), out);
                    split_chart(tris, std::move(bestHigh), out);
                    return;
                }
            }
            out.push_back({std::move(list), box});
        }

        bool pack(std::vector<Chart>& charts, std::span<const u32> order, int size)
        {
            struct Step
            {
                int x, y, width;
            };
            std::vector<Step> skyline{{0, 0, size}};
            for (const u32 index : order)
            {
                Chart& chart = charts[index];
                const int w = chart.box.width(), h = chart.box.height();
                int bestY = size, bestX = 0;
                size_t best = skyline.size();
                for (size_t i = 0; i < skyline.size() && skyline[i].x + w <= size; ++i)
                {
                    int y = 0;
                    for (size_t j = i; j < skyline.size() && skyline[j].x < skyline[i].x + w; ++j)
                        y = std::max(y, skyline[j].y);
                    if (y + h <= size && y < bestY)
                    {
                        bestY = y;
                        bestX = skyline[i].x;
                        best = i;
                    }
                }
                if (best == skyline.size())
                    return false;
                chart.x = bestX;
                chart.y = bestY;
                const int end = bestX + w;
                size_t last = best;
                while (last < skyline.size() && skyline[last].x + skyline[last].width <= end)
                    ++last;
                if (last < skyline.size() && skyline[last].x < end)
                {
                    skyline[last].width -= end - skyline[last].x;
                    skyline[last].x = end;
                }
                skyline.erase(skyline.begin() + std::ptrdiff_t(best), skyline.begin() + std::ptrdiff_t(last));
                skyline.insert(skyline.begin() + std::ptrdiff_t(best), Step{bestX, bestY + h, w});
            }
            return true;
        }

        void write_uvs(MeshData& mesh, std::span<const int> chartOfTriangle, const std::vector<Triangle>& tris,
                       const std::vector<Chart>& charts, float density, float size)
        {
            const size_t n = mesh.positions.size();
            constexpr int unset = -2;
            std::vector<int> chartOfVertex(n, unset);
            std::unordered_map<u64, u32> copies;
            const auto copy_vertex = [&](u32 v)
            {
                const size_t before = mesh.positions.size();
                const auto dup = [&](auto& attribute)
                {
                    if (attribute.size() == before)
                        attribute.push_back(attribute[v]);
                };
                dup(mesh.normals);
                dup(mesh.tangents);
                for (auto& uv : mesh.uvs)
                    dup(uv);
                dup(mesh.colors);
                dup(mesh.joints);
                dup(mesh.weights);
                dup(mesh.positions);
                return u32(before);
            };
            mesh.uvs[paint_uv_set].clear();
            for (size_t t = 0; t < chartOfTriangle.size(); ++t)
            {
                const int chart = chartOfTriangle[t];
                for (size_t k = 0; k < 3; ++k)
                {
                    u32& v = mesh.indices[t * 3 + k];
                    if (chartOfVertex[v] == unset || chartOfVertex[v] == chart)
                    {
                        chartOfVertex[v] = chart;
                        continue;
                    }
                    const auto [it, fresh] = copies.try_emplace(u64(v) << 32 | u32(chart), 0);
                    if (fresh)
                    {
                        it->second = copy_vertex(v);
                        chartOfVertex.push_back(chart);
                    }
                    v = it->second;
                }
            }
            auto& out = mesh.uvs[paint_uv_set];
            out.assign(mesh.positions.size(), {-1.0f, -1.0f});
            for (size_t v = 0; v < out.size(); ++v)
                if (chartOfVertex[v] >= 0)
                {
                    const Chart& chart = charts[size_t(chartOfVertex[v])];
                    const math::vec2 at =
                        project(mesh.positions[v], tris[chart.triangles.front()].facing) * density;
                    out[v] = {(at.x + float(chart.x - chart.box.left())) / size,
                              (at.y + float(chart.y - chart.box.top())) / size};
                }
        }

        void add_rims(const Chart& chart, const std::vector<Triangle>& tris, const ModelData& data, float density,
                      float size, std::vector<MeshData>& rims)
        {
            std::unordered_map<u64, u32> uses;
            for (const u32 t : chart.triangles)
                for (size_t k = 0; k < 3; ++k)
                    ++uses[edge_key(tris[t].corner[k], tris[t].corner[(k + 1) % 3])];
            for (const u32 index : chart.triangles)
            {
                const Triangle& t = tris[index];
                const float turn = turn_of(t.at);
                if (std::fabs(turn) < 1e-4f)
                    continue;
                const float du = ((t.depth[1] - t.depth[0]) * (t.at[2].y - t.at[0].y) -
                                  (t.depth[2] - t.depth[0]) * (t.at[1].y - t.at[0].y)) / turn;
                const float dv = ((t.depth[2] - t.depth[0]) * (t.at[1].x - t.at[0].x) -
                                  (t.depth[1] - t.depth[0]) * (t.at[2].x - t.at[0].x)) / turn;
                const MeshData& mesh = data.meshes[t.mesh];
                for (size_t k = 0; k < 3; ++k)
                {
                    const size_t e = (k + 1) % 3;
                    if (uses[edge_key(t.corner[k], t.corner[e])] != 1)
                        continue;
                    const math::vec2 a = t.at[k], b = t.at[e];
                    const float length = std::hypot(b.x - a.x, b.y - a.y);
                    if (length < 1e-4f)
                        continue;
                    const math::vec2 way{(b.x - a.x) / length, (b.y - a.y) / length};
                    const float side = turn > 0.0f ? 1.0f : -1.0f;
                    const math::vec2 out{way.y * side, -way.x * side};
                    MeshData& rim = rims[t.mesh];
                    const u32 base = u32(rim.positions.size());
                    const std::array<math::vec2, 4> corners{a - way * rim_along, b + way * rim_along,
                                                            b + way * rim_along + out * rim_out,
                                                            a - way * rim_along + out * rim_out};
                    for (size_t c = 0; c < corners.size(); ++c)
                    {
                        const math::vec2 at = corners[c];
                        const float depth = t.depth[0] + (at.x - t.at[0].x) * du + (at.y - t.at[0].y) * dv;
                        const float u = at.x / density, v = at.y / density;
                        rim.positions.push_back(t.facing >= 4  ? math::vec3{u, depth, v}
                                                : t.facing < 2 ? math::vec3{depth, v, u}
                                                               : math::vec3{u, v, depth});
                        const u32 vertex = mesh.indices[t.index * 3 + (c == 0 || c == 3 ? k : e)];
                        rim.normals.push_back(mesh.normals[vertex]);
                        rim.uvs[1].push_back({(at.x + float(chart.x - chart.box.left())) / size,
                                              (at.y + float(chart.y - chart.box.top())) / size});
                    }
                    rim.indices.insert(rim.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
                }
            }
        }
    }

    PaintLayout generate_paint_uvs(ModelData& data, float texelsPerUnit, int largest)
    {
        PaintLayout layout;
        float density = texelsPerUnit;
        std::vector<Triangle> tris = paintable_triangles(data, density);
        if (tris.empty())
            return layout;
        const std::vector<std::vector<u32>> layers = connected_layers(tris);

        std::vector<Chart> charts;
        std::vector<u32> order;
        int size = 0;
        while (true)
        {
            charts.clear();
            for (const std::vector<u32>& layer : layers)
                split_chart(tris, layer, charts);
            double area = 0.0;
            int widest = 0;
            for (const Chart& chart : charts)
            {
                area += double(chart.box.cost());
                widest = std::max({widest, chart.box.width(), chart.box.height()});
            }
            order.resize(charts.size());
            std::iota(order.begin(), order.end(), 0u);
            std::sort(order.begin(), order.end(),
                      [&](u32 a, u32 b)
                      {
                          const int ha = charts[a].box.height(), hb = charts[b].box.height();
                          return ha != hb ? ha > hb : charts[a].box.width() > charts[b].box.width();
                      });
            size = (std::max(widest, int(std::ceil(std::sqrt(area)))) + size_step - 1) / size_step * size_step;
            while (size <= largest && !pack(charts, order, size))
                size += size_step;
            if (size <= largest)
                break;
            constexpr float shrink = 0.9f;
            density *= shrink;
            for (Triangle& t : tris)
                for (math::vec2& p : t.at)
                    p = p * shrink;
        }

        layout.size = size;
        layout.texelsPerUnit = density;
        layout.charts = charts.size();
        std::vector<std::vector<int>> chartOfTriangle(data.meshes.size());
        for (size_t mi = 0; mi < data.meshes.size(); ++mi)
            if (data.meshes[mi].uvs[1].size() == data.meshes[mi].positions.size())
                chartOfTriangle[mi].assign(data.meshes[mi].indices.size() / 3, outside);
        for (size_t c = 0; c < charts.size(); ++c)
            for (const u32 t : charts[c].triangles)
                chartOfTriangle[tris[t].mesh][tris[t].index] = int(c);

        std::vector<MeshData> rims(data.meshes.size());
        for (const Chart& chart : charts)
            add_rims(chart, tris, data, density, float(size), rims);
        for (size_t mi = 0; mi < rims.size(); ++mi)
            if (!rims[mi].indices.empty())
            {
                rims[mi].material = data.meshes[mi].material;
                layout.rims.push_back(std::move(rims[mi]));
            }
        for (size_t mi = 0; mi < data.meshes.size(); ++mi)
            if (!chartOfTriangle[mi].empty())
                write_uvs(data.meshes[mi], chartOfTriangle[mi], tris, charts, density, float(size));
        return layout;
    }
}
