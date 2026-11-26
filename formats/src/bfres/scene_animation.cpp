#include "bfres_internal.hpp"

#include <stdexcept>

namespace
{
    constexpr size_t curve_stride = 36;

    bfrs::FSCN::CameraAnim load_camera_animation(filesys::ByteReader& r)
    {
        bfrs::FSCN::CameraAnim cam{};
        if (!r.magic("FCAM"))
            throw std::runtime_error("not fcam");
        cam.flags = r.read<u16>();
        r.read<u16>();
        cam.frameCount = r.read<u32>();
        const u8 curveCount = r.read<u8>();
        r.skip(3);
        r.read<u32>();
        cam.name = r.read_string_offset();
        const size_t curves = r.read_rel_offset();
        const size_t base = r.read_rel_offset();

        if (base)
        {
            r.seek(base);
            for (float& v : cam.base)
                v = r.read<float>();
        }
        for (u8 i = 0; i < curveCount; ++i)
        {
            r.seek(curves + size_t(i) * curve_stride);
            cam.curves.push_back(load_anim_curve(r));
        }
        return cam;
    }
}

BfresFile::FSCN load_scene_animation(filesys::ByteReader& r)
{
    bfrs::FSCN scene{};
    if (!r.magic("FSCN"))
        throw std::runtime_error("not fscn");
    scene.name = r.read_string_offset();
    r.read_string_offset();
    r.read<u16>();
    r.read<u16>();
    scene.lightCount = r.read<u16>();
    scene.fogCount = r.read<u16>();
    const size_t cameras = r.read_rel_offset();

    for (const auto& node : load_dictionary_at(r, cameras).nodes)
    {
        r.seek(node.dataOffset);
        scene.cameras.push_back(load_camera_animation(r));
    }
    return scene;
}