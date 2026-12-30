#include "graphics/render.hpp"
#include "graphics/render_internal.hpp"
#include "io/logger.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <span>
#include <string_view>
#include <vector>

using namespace graphics;

namespace
{
    constexpr u32 upload_interval = 5; // frames
    constexpr u32 meshes_per_frame = 4;
    constexpr int message_limit = 6; // between two summaries
    constexpr std::chrono::seconds summary_interval{10};

    // a bone may shrink its part to a point but the last row always stays 0 0 0 1
    bool usable(const math::mat4& m)
    {
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 4; ++r)
                if (!std::isfinite(m[c][r]))
                    return false;
        return std::fabs(m[0].w) < 1e-3f && std::fabs(m[1].w) < 1e-3f && std::fabs(m[2].w) < 1e-3f &&
               std::fabs(m[3].w - 1.0f) < 1e-3f;
    }

    struct Difference
    {
        size_t count = 0, zeroed = 0;
        size_t first = 0, last = 0;
    };

    // compares in steps of one vertex index or matrix
    Difference compare(std::span<const byte> wanted, std::span<const byte> found, size_t step)
    {
        Difference d;
        for (size_t i = 0; (i + 1) * step <= wanted.size(); ++i)
        {
            const std::span<const byte> part = found.subspan(i * step, step);
            if (std::memcmp(wanted.data() + i * step, part.data(), step) == 0)
                continue;

            if (d.count++ == 0)
                d.first = i;
            d.last = i;
            d.zeroed += std::all_of(part.begin(), part.end(), [](byte b) { return b == byte(0); });
        }
        return d;
    }
}

void RenderMgr::remember_mesh(MeshHandle mesh, const MeshDescriptor& descriptor)
{
    DataCheck::MeshCopy copy;
    copy.vertices.assign(descriptor.vertices.begin(), descriptor.vertices.end());
    copy.indices.assign(descriptor.indices.begin(), descriptor.indices.end());

    size_t unweighted = 0, outside = 0;
    if ((descriptor.format & VertexFormat::Joints) == VertexFormat::Joints)
        for (const Vertex& v : copy.vertices)
        {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k)
            {
                sum += v.weights[k];
                if (v.weights[k] != 0.0f)
                    copy.joints = std::max(copy.joints, u32(v.joints[k]) + 1);
            }
            unweighted += !(std::fabs(sum - 1.0f) < 0.05f);
        }
    for (u32 i : copy.indices)
        outside += i >= copy.vertices.size();

    if (unweighted || outside)
    {
        ++dataCheck->problems;
        LOG(Warn) << "[data check] mesh " << mesh << " was made with " << unweighted << " of " << copy.vertices.size()
                  << " vertices whose weights don't add up and " << outside << " indices out of range";
    }
    dataCheck->meshes[mesh] = std::move(copy);
}

void RenderMgr::forget_mesh(MeshHandle mesh) { dataCheck->meshes.erase(mesh); }

void RenderMgr::check_data(const FrameData& fd)
{
    DataCheck& check = *dataCheck;
    ++check.frame;
    check_poses();
    if (check.frame % upload_interval == 0)
        check_uploads(fd);
    check_meshes();

    if (const auto now = std::chrono::steady_clock::now(); now - check.lastSummary >= summary_interval)
    {
        check.lastSummary = now;
        LOG(Info) << "[data check] frame " << check.frame << ": " << check.meshes.size() << " meshes, read "
                  << check.meshesRead << " meshes and " << check.uploadsRead << " uploads back, " << check.problems
                  << " problems";
        check.meshesRead = check.uploadsRead = check.problems = 0;
        check.messages = 0;
    }
}

void RenderMgr::check_poses()
{
    DataCheck& check = *dataCheck;
    for (const DrawCall& dc : drawCalls)
    {
        if (dc.jointCount == 0)
            continue;
        const auto it = check.meshes.find(dc.mesh);
        const u32 needed = it != check.meshes.end() ? it->second.joints : 0;

        // bones this mesh needs but doesnt have
        if (needed > dc.jointCount || size_t(dc.jointOffset) + dc.jointCount > jointStaging.size())
        {
            ++check.problems;
            if (it != check.meshes.end() && !it->second.warned)
            {
                it->second.warned = true;
                LOG(Warn) << "[data check] frame " << check.frame << ": mesh " << dc.mesh << " uses " << needed
                          << " bones but was given " << dc.jointCount << " at " << dc.jointOffset << " of "
                          << jointStaging.size();
            }
            continue;
        }

        for (u32 j = 0; j < dc.jointCount; ++j)
        {
            const math::mat4& m = jointStaging[dc.jointOffset + j];
            if (usable(m) && usable(dc.model))
                continue;

            ++check.problems;
            if (check.messages++ < message_limit)
                LOG(Warn) << "[data check] frame " << check.frame << ": mesh " << dc.mesh << " was posed with a broken "
                          << (usable(m) ? "place" : "bone") << " " << j << " of " << dc.jointCount << ", moved to "
                          << m[3].x << " " << m[3].y << " " << m[3].z << " " << m[3].w;
            break;
        }
    }
}

void RenderMgr::check_uploads(const FrameData& fd)
{
    DataCheck& check = *dataCheck;
    std::vector<byte> found;
    const auto read = [&](std::string_view what, const rhi::TransientAlloc& a, std::uint64_t bytes, size_t step)
    {
        if (bytes == 0)
            return;
        found.resize(size_t(bytes));
        device->read_buffer(a.buffer, a.offset, found);
        ++check.uploadsRead;

        const Difference d = compare({static_cast<const byte*>(a.cpu), size_t(bytes)}, found, step);
        if (d.count == 0)
            return;

        ++check.problems;
        if (check.messages++ < message_limit)
            LOG(Warn) << "[data check] frame " << check.frame << ": " << d.count << " of " << bytes / step << " " << what
                      << " differ on the GPU, " << d.zeroed << " of them empty, from " << d.first << " to " << d.last
                      << ", buffer offset " << a.offset;
    };

    read("bones", fd.joints, fd.jointBytes, sizeof(math::mat4));
    read("objects", fd.objects, std::uint64_t(drawCalls.size()) * fd.objectStride, fd.objectStride);
    read("cameras", fd.camera, sizeof(CameraData), sizeof(CameraData));
}

void RenderMgr::check_meshes()
{
    DataCheck& check = *dataCheck;
    std::vector<byte> found;
    u32 left = meshes_per_frame;

    // a few each frame until every mesh had its turn then start over
    for (size_t tries = 0; tries < meshes.size() && left > 0; ++tries)
    {
        const MeshHandle h = check.nextMesh % MeshHandle(meshes.size());
        check.nextMesh = h + 1;
        const auto it = check.meshes.find(h);
        if (it == check.meshes.end() || !meshes[h].alive)
            continue;

        const GpuMesh& mesh = meshes[h];
        const FormatPool& pool = pools.at(mesh.fmt);
        DataCheck::MeshCopy& copy = it->second;
        const std::span<const byte> vertices{reinterpret_cast<const byte*>(copy.vertices.data()),
                                              copy.vertices.size() * sizeof(Vertex)};
        const std::span<const byte> indices{reinterpret_cast<const byte*>(copy.indices.data()),
                                             copy.indices.size() * sizeof(u32)};

        found.resize(vertices.size());
        device->read_buffer(pool.vbo, std::uint64_t(mesh.base_vtx) * sizeof(Vertex), found);
        const Difference v = compare(vertices, found, sizeof(Vertex));
        found.resize(indices.size());
        device->read_buffer(pool.ibo, std::uint64_t(mesh.first_idx) * sizeof(u32), found);
        const Difference i = compare(indices, found, sizeof(u32));

        ++check.meshesRead;
        --left;

        // say it once and again when it changes
        const bool bad = v.count > 0 || i.count > 0;
        check.problems += bad;
        if (bad == copy.bad)
            continue;
        copy.bad = bad;

        if (!bad)
        {
            LOG(Warn) << "[data check] frame " << check.frame << ": mesh " << h << " is right again";
            continue;
        }
        LOG(Warn) << "[data check] frame " << check.frame << ": mesh " << h << " (format " << u32(mesh.fmt)
                  << ", first vertex " << mesh.base_vtx << ", first index " << mesh.first_idx << ") differs on the GPU: "
                  << v.count << " of " << copy.vertices.size() << " vertices, " << v.zeroed << " of them empty, from "
                  << v.first << " to " << v.last << ", and " << i.count << " of " << copy.indices.size() << " indices, "
                  << i.zeroed << " of them empty, from " << i.first << " to " << i.last;
    }
}
