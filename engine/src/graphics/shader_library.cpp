#include "graphics/shader_library.hpp"

#if defined(ENGINE_SHADER_HOT_RELOAD)
#include <shaderc/shader_compiler.hpp>
#endif

#include <map>
#include <string>

namespace graphics
{
    namespace
    {
        rhi::ParamType param_type(const std::string& t)
        {
            static const std::map<std::string, rhi::ParamType> types = {
                {"float", rhi::ParamType::Float}, {"vec2", rhi::ParamType::Vec2},   {"vec3", rhi::ParamType::Vec3},
                {"vec4", rhi::ParamType::Vec4},   {"int", rhi::ParamType::Int},     {"ivec2", rhi::ParamType::IVec2},
                {"ivec3", rhi::ParamType::IVec3}, {"ivec4", rhi::ParamType::IVec4}, {"uint", rhi::ParamType::UInt},
                {"uvec2", rhi::ParamType::UVec2}, {"uvec3", rhi::ParamType::UVec3}, {"uvec4", rhi::ParamType::UVec4},
                {"bool", rhi::ParamType::Bool},   {"mat4", rhi::ParamType::Mat4}};
            const auto it = types.find(t);
            return it != types.end() ? it->second : rhi::ParamType::Unknown;
        }

        PixelFormat image_format(const std::string& f)
        {
            if (f == "r32ui")
                return PixelFormat::R32Uint;
            if (f == "rg8")
                return PixelFormat::RG8;
            if (f == "rgba8")
                return PixelFormat::RGBA8;
            if (f == "rgba16f")
                return PixelFormat::RGBA16F;
            if (f == "rgba32f")
                return PixelFormat::RGBA32F;
            return PixelFormat::None;
        }

        rhi::ShaderStage stage(shaderc::Stage s)
        {
            switch (s)
            {
                case shaderc::Stage::Vertex:
                    return rhi::ShaderStage::Vertex;
                case shaderc::Stage::Fragment:
                    return rhi::ShaderStage::Fragment;
                case shaderc::Stage::Compute:
                    return rhi::ShaderStage::Compute;
            }
            return rhi::ShaderStage::Vertex;
        }
    }

    std::string shader_directory()
    {
#if defined(ENGINE_SHADER_OUTPUT_DIR)
        return ENGINE_SHADER_OUTPUT_DIR;
#else
        return "assets/shaders/compiled";
#endif
    }

    bool load_shader_program(const std::string& name, shaderc::Program& out, std::string& error)
    {
        return shaderc::read_program(shader_directory(), name, out, &error);
    }

    bool can_compile_shaders()
    {
#if defined(ENGINE_SHADER_HOT_RELOAD)
        return true;
#else
        return false;
#endif
    }

    bool compile_shader_program(const shaderc::Program& current, shaderc::Program& out, std::string& log)
    {
#if defined(ENGINE_SHADER_HOT_RELOAD)
        if (!shaderc::compile_program(shaderc::spec_from_program(current), {}, out, log))
            return false;
        std::string error;
        if (!shaderc::write_program(out, shader_directory(), &error))
            log = error;
        return true;
#else
        log = "this build can't compile shaders";
        return false;
#endif
    }

    rhi::ShaderDesc shader_desc(const shaderc::Program& p, rhi::Backend backend)
    {
        rhi::ShaderDesc d;
        const bool metal = backend == rhi::Backend::Metal;
        const bool deko = backend == rhi::Backend::Deko3d;
        d.kind = metal ? rhi::ShaderCodeKind::Msl : deko ? rhi::ShaderCodeKind::Dksh : rhi::ShaderCodeKind::Glsl;
        d.label = p.name.c_str();
        d.preciseMath = shaderc::requires_precise_math(p.name);
        for (const shaderc::StageOutput& s : p.stages)
            d.stages.push_back({stage(s.stage), metal ? s.msl : deko ? s.dksh : s.glsl, metal ? s.mslEntry : std::string("main")});
        return d;
    }

    rhi::ShaderReflection shader_reflection(const shaderc::Program& p, rhi::Backend backend)
    {
        const bool metal = backend == rhi::Backend::Metal;
        rhi::ShaderReflection r;
        for (int i = 0; i < 3; ++i)
            r.localSize[i] = p.localSize[size_t(i)];

        for (const shaderc::Resource& res : p.resources)
        {
            rhi::ShaderBinding b;
            b.name = res.name;
            if (res.kind == "uniform_buffer" || res.kind == "storage_buffer")
            {
                b.kind =
                    res.kind == "uniform_buffer" ? rhi::BindingKind::UniformBuffer : rhi::BindingKind::StorageBuffer;
                b.slot = u32(metal ? res.msl : res.gl);
                b.size = res.size;
                for (const shaderc::Member& m : res.members)
                    b.members.push_back({m.name, m.offset, m.size, param_type(m.type)});
                r.bindings.push_back(std::move(b));
            }
            else if (res.kind == "storage_image")
            {
                b.kind = rhi::BindingKind::StorageImage;
                b.slot = u32(metal ? res.msl : res.gl);
                b.format = image_format(res.format);
                r.bindings.push_back(std::move(b));
            }
            else if (res.kind == "texture")
            {
                b.kind = rhi::BindingKind::Texture;
                b.textureType = res.dim == "cube"      ? rhi::TextureType::Cube
                                : res.dim == "2darray" ? rhi::TextureType::Tex2DArray
                                                       : rhi::TextureType::Tex2D;
                if (metal)
                {
                    b.slot = u32(res.msl);
                    b.combined = res.combined;
                    b.samplerSlot = res.combined ? u32(res.mslSampler) : UINT32_MAX;
                    r.bindings.push_back(std::move(b));
                }
                else
                    for (const shaderc::GlUnit& u : res.glUnits)
                    {
                        rhi::ShaderBinding unit = b;
                        unit.slot = u32(u.unit);
                        unit.sampler = u.sampler;
                        r.bindings.push_back(std::move(unit));
                    }
            }
            else if (res.kind == "sampler" && metal)
            {
                b.kind = rhi::BindingKind::Sampler;
                b.slot = u32(res.msl);
                r.bindings.push_back(std::move(b));
            }
        }
        return r;
    }
}
