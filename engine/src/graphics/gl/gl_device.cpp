#include "graphics/gl/gl_device.hpp"

#include <glad/glad.h>

#include <imgui.h>
#include <imgui_impl_opengl3.h>
#include <SDL.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <format>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>
#include "debug/ui_style.hpp"
#include "io/logger.hpp"

#include <mutex>
#include <string_view>
#include <unordered_map>

namespace graphics::gl
{
    namespace
    {
        constexpr int repeated_message_limit = 3;

        void APIENTRY debug_callback(GLenum, GLenum type, GLuint id, GLenum severity, GLsizei, const GLchar* msg, const void*)
        {
            if (severity == GL_DEBUG_SEVERITY_NOTIFICATION)
                return;
            static std::mutex mutex;
            static std::unordered_map<GLuint, int> seen;
            {
                std::lock_guard lock(mutex);
                if (++seen[id] > repeated_message_limit)
                    return;
            }
            if (type == GL_DEBUG_TYPE_ERROR || severity == GL_DEBUG_SEVERITY_HIGH)
                LOG(Error) << "[opengl] " << id << ": " << msg;
            else
                LOG(Warn) << "[opengl] " << id << ": " << msg;
        }

        void check_allocation(const char* what, std::uint64_t bytes)
        {
            for (GLenum e = glGetError(); e != GL_NO_ERROR; e = glGetError())
                if (e == GL_OUT_OF_MEMORY)
                    throw std::runtime_error(string_format("the GPU is out of memory (%s, %llu KB)", what,
                                                           static_cast<unsigned long long>(bytes >> 10)));
        }

        GLint limit(GLenum name)
        {
            GLint v = 0;
            glGetIntegerv(name, &v);
            return v;
        }

        void log_limits()
        {
            const auto text = [](GLenum name)
            {
                const GLubyte* s = glGetString(name);
                return s ? reinterpret_cast<const char*>(s) : "?";
            };
            LOG(Info) << "[opengl] " << text(GL_VENDOR) << ", " << text(GL_RENDERER) << ", " << text(GL_VERSION);
            LOG(Info) << "[opengl]   storage buffers: " << limit(GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS) << " bindings, "
                      << limit(GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS) << " vertex, "
                      << limit(GL_MAX_FRAGMENT_SHADER_STORAGE_BLOCKS) << " fragment, "
                      << limit(GL_MAX_COMPUTE_SHADER_STORAGE_BLOCKS) << " compute, "
                      << (limit(GL_MAX_SHADER_STORAGE_BLOCK_SIZE) >> 20) << " MB each";
            LOG(Info) << "[opengl]   uniform block: " << limit(GL_MAX_UNIFORM_BLOCK_SIZE)
                      << " bytes, texture size: " << limit(GL_MAX_TEXTURE_SIZE)
                      << ", array layers: " << limit(GL_MAX_ARRAY_TEXTURE_LAYERS)
                      << ", texture units: " << limit(GL_MAX_TEXTURE_IMAGE_UNITS)
                      << ", workgroup invocations: " << limit(GL_MAX_COMPUTE_WORK_GROUP_INVOCATIONS);
            bool s3tc = false, rgtc = false;
            for (GLint i = 0, n = limit(GL_NUM_EXTENSIONS); i < n; ++i)
            {
                const std::string_view name = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, GLuint(i)));
                s3tc = s3tc || name == "GL_EXT_texture_compression_s3tc";
                rgtc = rgtc || name == "GL_ARB_texture_compression_rgtc" || name == "GL_EXT_texture_compression_rgtc";
            }
            LOG(Info) << "[opengl]   BC1-3 textures: " << (s3tc ? "yes" : "no") << ", BC4-5: " << (rgtc ? "yes" : "core");
            if (!s3tc)
                LOG(Error) << "[opengl] this driver has no BC1-3 textures, so models won't have textures";
        }

        std::uint64_t align_up(std::uint64_t v, std::uint64_t a) { return a ? (v + a - 1) / a * a : v; }

        GLenum texture_target(rhi::TextureType t)
        {
            return t == rhi::TextureType::Cube         ? GL_TEXTURE_CUBE_MAP
                   : t == rhi::TextureType::Tex2DArray ? GL_TEXTURE_2D_ARRAY
                                                       : GL_TEXTURE_2D;
        }

        GLenum attachment_point(PixelFormat f)
        {
            return has_stencil(f) ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT;
        }

        constexpr std::uint64_t initial_ring_bytes = 4u << 20;
    }

    FormatInfo format_info(PixelFormat f)
    {
        switch (f)
        {
            case PixelFormat::R8:
                return {GL_R8, GL_RED, GL_UNSIGNED_BYTE};
            case PixelFormat::RG8:
                return {GL_RG8, GL_RG, GL_UNSIGNED_BYTE};
            case PixelFormat::RGB8:
                return {GL_RGB8, GL_RGB, GL_UNSIGNED_BYTE};
            case PixelFormat::RGB8Srgb:
                return {GL_SRGB8, GL_RGB, GL_UNSIGNED_BYTE};
            case PixelFormat::RGBA8:
                return {GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE};
            case PixelFormat::RGBA8Srgb:
                return {GL_SRGB8_ALPHA8, GL_RGBA, GL_UNSIGNED_BYTE};
            case PixelFormat::BGRA8:
                return {GL_RGBA8, GL_BGRA, GL_UNSIGNED_BYTE};
            case PixelFormat::BGRA8Srgb:
                return {GL_SRGB8_ALPHA8, GL_BGRA, GL_UNSIGNED_BYTE};
            case PixelFormat::RGBA16F:
                return {GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT};
            case PixelFormat::RGBA32F:
                return {GL_RGBA32F, GL_RGBA, GL_FLOAT};
            case PixelFormat::RG32F:
                return {GL_RG32F, GL_RG, GL_FLOAT};
            case PixelFormat::R32Uint:
                return {GL_R32UI, GL_RED_INTEGER, GL_UNSIGNED_INT};
            case PixelFormat::Depth32F:
                return {GL_DEPTH_COMPONENT32F, GL_DEPTH_COMPONENT, GL_FLOAT};
            case PixelFormat::Depth24Stencil8:
                return {GL_DEPTH24_STENCIL8, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8};
            case PixelFormat::Depth32FStencil8:
                return {GL_DEPTH32F_STENCIL8, GL_DEPTH_STENCIL, GL_FLOAT_32_UNSIGNED_INT_24_8_REV};
            case PixelFormat::BC1:
                return {0x83F1, GL_RGBA, GL_UNSIGNED_BYTE};
            case PixelFormat::BC1Srgb:
                return {0x8C4D, GL_RGBA, GL_UNSIGNED_BYTE};
            case PixelFormat::BC2:
                return {0x83F2, GL_RGBA, GL_UNSIGNED_BYTE};
            case PixelFormat::BC2Srgb:
                return {0x8C4E, GL_RGBA, GL_UNSIGNED_BYTE};
            case PixelFormat::BC3:
                return {0x83F3, GL_RGBA, GL_UNSIGNED_BYTE};
            case PixelFormat::BC3Srgb:
                return {0x8C4F, GL_RGBA, GL_UNSIGNED_BYTE};
            case PixelFormat::BC4:
                return {GL_COMPRESSED_RED_RGTC1, GL_RED, GL_UNSIGNED_BYTE};
            case PixelFormat::BC5:
                return {GL_COMPRESSED_RG_RGTC2, GL_RG, GL_UNSIGNED_BYTE};
            case PixelFormat::None:
                break;
        }
        throw std::runtime_error("[opengl] unsupported pixel format");
    }

    GLenum blend_factor(BlendFactor f)
    {
        switch (f)
        {
            case BlendFactor::Zero:
                return GL_ZERO;
            case BlendFactor::One:
                return GL_ONE;
            case BlendFactor::DstColor:
                return GL_DST_COLOR;
            case BlendFactor::InvDstColor:
                return GL_ONE_MINUS_DST_COLOR;
            case BlendFactor::SrcAlpha:
                return GL_SRC_ALPHA;
            case BlendFactor::InvSrcAlpha:
                return GL_ONE_MINUS_SRC_ALPHA;
            case BlendFactor::DstAlpha:
                return GL_DST_ALPHA;
            case BlendFactor::InvDstAlpha:
                return GL_ONE_MINUS_DST_ALPHA;
            case BlendFactor::SrcColor:
                return GL_SRC_COLOR;
            case BlendFactor::InvSrcColor:
                return GL_ONE_MINUS_SRC_COLOR;
        }
        return GL_ONE;
    }

    GLenum blend_op(BlendOp o)
    {
        switch (o)
        {
            case BlendOp::Subtract:
                return GL_FUNC_SUBTRACT;
            case BlendOp::ReverseSubtract:
                return GL_FUNC_REVERSE_SUBTRACT;
            case BlendOp::Min:
                return GL_MIN;
            case BlendOp::Max:
                return GL_MAX;
            default:
                return GL_FUNC_ADD;
        }
    }

    GLenum compare_op(rhi::CompareOp c)
    {
        switch (c)
        {
            case rhi::CompareOp::Never:
                return GL_NEVER;
            case rhi::CompareOp::Less:
                return GL_LESS;
            case rhi::CompareOp::LessEqual:
                return GL_LEQUAL;
            case rhi::CompareOp::Equal:
                return GL_EQUAL;
            case rhi::CompareOp::Greater:
                return GL_GREATER;
            case rhi::CompareOp::Always:
                return GL_ALWAYS;
        }
        return GL_LESS;
    }

    GLint wrap_mode(rhi::Wrap w)
    {
        return w == rhi::Wrap::Repeat ? GL_REPEAT : w == rhi::Wrap::Mirror ? GL_MIRRORED_REPEAT : GL_CLAMP_TO_EDGE;
    }

    std::unique_ptr<rhi::Device> create_device(const rhi::DeviceDesc& desc) { return std::make_unique<GlDevice>(desc); }

    GlDevice::GlDevice(const rhi::DeviceDesc& desc) : window(desc.window), cmd(*this)
    {
        if (desc.headless || !window)
            throw std::runtime_error("[opengl] the OpenGL backend needs a window");

        context = SDL_GL_CreateContext(window);
        if (!context)
            throw std::runtime_error(SDL_GetError());
        SDL_GL_MakeCurrent(window, context);

        if (!gladLoadGLLoader(reinterpret_cast<GLADloadproc>(SDL_GL_GetProcAddress)))
        {
            SDL_GL_DeleteContext(context);
            throw std::runtime_error("Failed to initialize OpenGL context");
        }
        if (!GLAD_GL_VERSION_4_5)
        {
            SDL_GL_DeleteContext(context);
            throw std::runtime_error("the OpenGL renderer needs OpenGL 4.5");
        }

        SDL_GL_SetSwapInterval(desc.vsync ? 1 : 0);
        if (desc.debug && glDebugMessageCallback)
        {
            glEnable(GL_DEBUG_OUTPUT);
#ifndef NDEBUG
            glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
#endif
            glDebugMessageCallback(debug_callback, nullptr);
        }

        glEnable(GL_FRAMEBUFFER_SRGB);
        glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);

        const bool khr = SDL_GL_ExtensionSupported("GL_KHR_parallel_shader_compile");
        const bool parallel =
            desc.parallelShaders && (khr || SDL_GL_ExtensionSupported("GL_ARB_parallel_shader_compile"));
        builder = std::make_unique<ShaderBuilder>(
            desc.shaderCache, parallel,
            parallel ? reinterpret_cast<ShaderBuilder::MaxThreadsProc>(SDL_GL_GetProcAddress(
                           khr ? "glMaxShaderCompilerThreadsKHR" : "glMaxShaderCompilerThreadsARB"))
                     : nullptr);

        deviceCaps.backendName = "OpenGL";
        if (const GLubyte* r = glGetString(GL_RENDERER))
            deviceCaps.name = reinterpret_cast<const char*>(r);
        GLint v = 0;
        glGetIntegerv(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, &v);
        deviceCaps.uniformAlignment = u32(std::max(v, 1));
        glGetIntegerv(GL_SHADER_STORAGE_BUFFER_OFFSET_ALIGNMENT, &v);
        deviceCaps.storageAlignment = u32(std::max(v, 1));
        for (GLuint i = 0; i < 3; ++i)
        {
            GLint g = 0;
            glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_COUNT, i, &g);
            deviceCaps.maxComputeGroups[i] = u32(g);
        }
        glGetIntegerv(GL_MAX_COMPUTE_WORK_GROUP_INVOCATIONS, &v);
        deviceCaps.maxThreadsPerGroup = u32(v);
        glGetIntegerv(GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS, &v);
        deviceCaps.maxStorageBuffers = u32(v);
        glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &v);
        deviceCaps.maxSamplersPerStage = u32(v);
        deviceCaps.timestamps = true;
        log_limits();

        int w = 0, h = 0;
        SDL_GL_GetDrawableSize(window, &w, &h);
        swapWidth = u32(std::max(w, 1));
        swapHeight = u32(std::max(h, 1));
        GlTexture sc;
        sc.swapchain = true;
        sc.format = PixelFormat::RGBA8Srgb;
        sc.width = swapWidth;
        sc.height = swapHeight;
        swapchain = textures.add(std::move(sc));

        rings.resize(std::max<u32>(desc.framesInFlight, 1));
    }

    GlDevice::~GlDevice()
    {
        if (imguiReady)
            ImGui_ImplOpenGL3_Shutdown();
        for (auto& [s, sync] : fences)
            glDeleteSync(sync);
        for (FrameRing& r : rings)
            release_ring(r);
        for (auto& f : framebuffers)
            glDeleteFramebuffers(1, &f.fbo);
        for (auto& [layout, vao] : vertexArrays)
            glDeleteVertexArrays(1, &vao);
        buffers.each(
            [](GlBuffer& b)
            {
                glDeleteBuffers(1, &b.name);
                if (b.copy)
                    glDeleteBuffers(1, &b.copy);
            });
        textures.each(
            [](GlTexture& t)
            {
                if (t.name)
                    glDeleteTextures(1, &t.name);
            });
        samplers.each([](GlSampler& s) { glDeleteSamplers(1, &s.name); });
        shaders.each([](GlShader& s) { glDeleteProgram(s.program); });
        builder.reset();
        if (context)
            SDL_GL_DeleteContext(context);
    }

    rhi::BufferId GlDevice::create_buffer(const rhi::BufferDesc& desc, std::span<const byte> initialData)
    {
        if (desc.size == 0)
            throw std::runtime_error("buffer size is 0");
        if (initialData.size() > desc.size)
            throw std::runtime_error("buffer initial data is bigger than the buffer");

        GlBuffer b;
        b.size = desc.size;
        b.memory = desc.memory;
        glCreateBuffers(1, &b.name);
        glNamedBufferStorage(b.name, GLsizeiptr(desc.size), nullptr, GL_DYNAMIC_STORAGE_BIT);
        const u8 zero = 0;
        glClearNamedBufferData(b.name, GL_R8UI, GL_RED_INTEGER, GL_UNSIGNED_BYTE, &zero);
        if (!initialData.empty())
            glNamedBufferSubData(b.name, 0, GLsizeiptr(initialData.size()), initialData.data());
        if (b.memory == rhi::MemoryHint::Readback)
        {
            constexpr GLbitfield access = GL_MAP_READ_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
            glCreateBuffers(1, &b.copy);
            glNamedBufferStorage(b.copy, GLsizeiptr(desc.size), nullptr, access | GL_CLIENT_STORAGE_BIT);
            b.view = static_cast<const byte*>(glMapNamedBufferRange(b.copy, 0, GLsizeiptr(desc.size), access));
        }
        check_allocation("buffer", desc.size);
        const rhi::BufferId id = buffers.add(std::move(b));
        note_change(id, buffers.at(id));
        return id;
    }

    void GlDevice::destroy(rhi::BufferId id)
    {
        GlBuffer b;
        if (!buffers.remove(id, b))
            return;
        glDeleteBuffers(1, &b.name);
        if (b.copy)
            glDeleteBuffers(1, &b.copy);
    }

    void GlDevice::update_buffer(rhi::BufferId id, std::uint64_t offset, std::span<const byte> data)
    {
        GlBuffer& b = buffers.at(id);
        if (offset + data.size() > b.size)
            throw std::runtime_error("buffer update out of range");
        if (data.empty())
            return;
        glNamedBufferSubData(b.name, GLintptr(offset), GLsizeiptr(data.size()), data.data());
        note_change(id, b);
    }

    void GlDevice::read_buffer(rhi::BufferId id, std::uint64_t offset, std::span<byte> out)
    {
        GlBuffer& b = buffers.at(id);
        if (offset + out.size() > b.size)
            throw std::runtime_error("buffer read out of range");
        if (b.view && !b.changed && (completed >= b.copySerial || completed_serial() >= b.copySerial))
        {
            std::memcpy(out.data(), b.view + offset, out.size());
            return;
        }
        glMemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);
        glGetNamedBufferSubData(b.name, GLintptr(offset), GLsizeiptr(out.size()), out.data());
    }

    const byte* GlDevice::mapped(rhi::BufferId) { return nullptr; }

    void GlDevice::note_change(rhi::BufferId id, GlBuffer& b)
    {
        if (!b.view || b.changed)
            return;
        b.changed = true;
        changed.push_back(id);
    }

    void GlDevice::copy_changed()
    {
        if (changed.empty())
            return;
        glMemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);
        for (rhi::BufferId id : changed)
            if (GlBuffer* b = buffers.get(id))
            {
                glCopyNamedBufferSubData(b->name, b->copy, 0, 0, GLsizeiptr(b->size));
                b->changed = false;
                b->copySerial = serial;
            }
        glMemoryBarrier(GL_CLIENT_MAPPED_BUFFER_BARRIER_BIT);
        changed.clear();
    }

    rhi::TextureId GlDevice::create_texture(const rhi::TextureDesc& desc)
    {
        GlTexture t;
        t.target = texture_target(desc.type);
        t.type = desc.type;
        t.format = desc.format;
        t.width = std::max<u32>(desc.width, 1);
        t.height = std::max<u32>(desc.height, 1);
        t.mips = std::max<u32>(desc.mipLevels, 1);
        glCreateTextures(t.target, 1, &t.name);
        if (desc.type == rhi::TextureType::Tex2DArray)
            glTextureStorage3D(t.name, GLsizei(t.mips), format_info(desc.format).internal, GLsizei(t.width),
                               GLsizei(t.height), GLsizei(std::max<u32>(desc.layers, 1)));
        else
            glTextureStorage2D(t.name, GLsizei(t.mips), format_info(desc.format).internal, GLsizei(t.width),
                               GLsizei(t.height));
        check_allocation("texture", std::uint64_t(t.width) * t.height * std::max<u32>(desc.layers, 1));
        const bool integer = desc.format == PixelFormat::R32Uint || is_depth_format(desc.format);
        glTextureParameteri(t.name, GL_TEXTURE_MIN_FILTER, integer ? GL_NEAREST : GL_LINEAR);
        glTextureParameteri(t.name, GL_TEXTURE_MAG_FILTER, integer ? GL_NEAREST : GL_LINEAR);
        glTextureParameteri(t.name, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTextureParameteri(t.name, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        if (desc.swizzle != default_swizzle)
        {
            static constexpr GLint channels[8] = {GL_RED, GL_GREEN, GL_BLUE, GL_ALPHA, GL_ZERO, GL_ONE, GL_ONE, GL_ONE};
            const GLint swizzle[4] = {channels[(desc.swizzle >> 24) & 7], channels[(desc.swizzle >> 16) & 7],
                                      channels[(desc.swizzle >> 8) & 7], channels[desc.swizzle & 7]};
            glTextureParameteriv(t.name, GL_TEXTURE_SWIZZLE_RGBA, swizzle);
        }
        return textures.add(std::move(t));
    }

    void GlDevice::destroy(rhi::TextureId id)
    {
        GlTexture t;
        if (!textures.remove(id, t))
            return;
        if (t.name)
        {
            forget_framebuffers(t.name);
            glDeleteTextures(1, &t.name);
        }
    }

    void GlDevice::upload_texture(rhi::TextureId id, u32 slice, u32 mip, std::span<const byte> pixels)
    {
        GlTexture& t = textures.at(id);
        const FormatInfo f = format_info(t.format);
        const u32 w = std::max<u32>(t.width >> mip, 1), h = std::max<u32>(t.height >> mip, 1);
        if (pixels.size() < image_size(t.format, w, h))
            throw std::runtime_error("texture upload is smaller than the texture");
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        if (is_compressed(t.format))
        {
            const GLsizei bytes = GLsizei(image_size(t.format, w, h));
            if (t.type == rhi::TextureType::Cube || t.type == rhi::TextureType::Tex2DArray)
                glCompressedTextureSubImage3D(t.name, GLint(mip), 0, 0, GLint(slice), GLsizei(w), GLsizei(h), 1,
                                              f.internal, bytes, pixels.data());
            else
                glCompressedTextureSubImage2D(t.name, GLint(mip), 0, 0, GLsizei(w), GLsizei(h), f.internal, bytes,
                                              pixels.data());
            return;
        }
        if (t.type == rhi::TextureType::Cube || t.type == rhi::TextureType::Tex2DArray)
            glTextureSubImage3D(t.name, GLint(mip), 0, 0, GLint(slice), GLsizei(w), GLsizei(h), 1, f.format, f.type,
                                pixels.data());
        else
            glTextureSubImage2D(t.name, GLint(mip), 0, 0, GLsizei(w), GLsizei(h), f.format, f.type, pixels.data());
    }

    void GlDevice::read_texture(rhi::TextureId id, u32 slice, u32 mip, std::span<byte> out)
    {
        GlTexture& t = textures.at(id);
        const FormatInfo f = format_info(t.format);
        const u32 w = std::max<u32>(t.width >> mip, 1), h = std::max<u32>(t.height >> mip, 1);
        glMemoryBarrier(GL_TEXTURE_UPDATE_BARRIER_BIT | GL_SHADER_IMAGE_ACCESS_BARRIER_BIT |
                        GL_FRAMEBUFFER_BARRIER_BIT);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glGetTextureSubImage(t.name, GLint(mip), 0, 0, GLint(slice), GLsizei(w), GLsizei(h), 1, f.format, f.type,
                             GLsizei(out.size()), out.data());
    }

    rhi::SamplerId GlDevice::create_sampler(const rhi::SamplerDesc& d)
    {
        GlSampler s;
        glCreateSamplers(1, &s.name);
        GLint minFilter;
        if (d.mip == rhi::MipFilter::None)
            minFilter = d.min == rhi::Filter::Linear ? GL_LINEAR : GL_NEAREST;
        else if (d.mip == rhi::MipFilter::Linear)
            minFilter = d.min == rhi::Filter::Linear ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_LINEAR;
        else
            minFilter = d.min == rhi::Filter::Linear ? GL_LINEAR_MIPMAP_NEAREST : GL_NEAREST_MIPMAP_NEAREST;
        glSamplerParameteri(s.name, GL_TEXTURE_MIN_FILTER, minFilter);
        glSamplerParameteri(s.name, GL_TEXTURE_MAG_FILTER, d.mag == rhi::Filter::Linear ? GL_LINEAR : GL_NEAREST);
        glSamplerParameteri(s.name, GL_TEXTURE_WRAP_S, wrap_mode(d.u));
        glSamplerParameteri(s.name, GL_TEXTURE_WRAP_T, wrap_mode(d.v));
        glSamplerParameteri(s.name, GL_TEXTURE_WRAP_R, wrap_mode(d.w));
        return samplers.add(std::move(s));
    }

    void GlDevice::destroy(rhi::SamplerId id)
    {
        GlSampler s;
        if (samplers.remove(id, s))
            glDeleteSamplers(1, &s.name);
    }

    rhi::ShaderId GlDevice::create_shader(const rhi::ShaderDesc& desc, rhi::ShaderReflection& reflection)
    {
        GlShader s;
        s.program = builder->finish(desc, s.compute);
        try
        {
            if (desc.kind == rhi::ShaderCodeKind::GlslSource)
                reflection = reflect_program(s.program, s.compute);
        }
        catch (...)
        {
            glDeleteProgram(s.program);
            throw;
        }
        return shaders.add(std::move(s));
    }

    void GlDevice::destroy(rhi::ShaderId id)
    {
        GlShader s;
        if (shaders.remove(id, s))
            glDeleteProgram(s.program);
    }

    GLuint GlDevice::vertex_array(const rhi::VertexLayout& layout)
    {
        for (auto& [l, vao] : vertexArrays)
            if (l == layout)
                return vao;

        GLuint vao = 0;
        glCreateVertexArrays(1, &vao);
        GLint bound = 0;
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &bound);
        glBindVertexArray(vao);
        for (const rhi::VertexAttribute& a : layout.attributes)
        {
            glEnableVertexArrayAttrib(vao, a.location);
            switch (a.format)
            {
                case rhi::VertexAttribFormat::Float2:
                    glVertexArrayAttribFormat(vao, a.location, 2, GL_FLOAT, GL_FALSE, a.offset);
                    break;
                case rhi::VertexAttribFormat::Float3:
                    glVertexArrayAttribFormat(vao, a.location, 3, GL_FLOAT, GL_FALSE, a.offset);
                    break;
                case rhi::VertexAttribFormat::Float4:
                    glVertexArrayAttribFormat(vao, a.location, 4, GL_FLOAT, GL_FALSE, a.offset);
                    break;
                case rhi::VertexAttribFormat::UShort4:
                    glVertexAttribIFormat(a.location, 4, GL_UNSIGNED_SHORT, a.offset);
                    break;
                case rhi::VertexAttribFormat::UByte4Norm:
                    glVertexArrayAttribFormat(vao, a.location, 4, GL_UNSIGNED_BYTE, GL_TRUE, a.offset);
                    break;
            }
            glVertexArrayAttribBinding(vao, a.location, 0);
        }
        glBindVertexArray(GLuint(bound));
        vertexArrays.emplace_back(layout, vao);
        return vao;
    }

    rhi::PipelineId GlDevice::create_pipeline(const rhi::GraphicsPipelineDesc& desc)
    {
        GlShader* s = shaders.get(desc.shader);
        if (!s || s->compute)
            return {};
        GlPipeline p;
        p.program = s->program;
        p.vao = vertex_array(desc.vertex);
        p.stride = desc.vertex.stride;
        p.raster = desc.raster;
        p.depth = desc.depth;
        p.blend = desc.blend;
        return pipelines.add(std::move(p));
    }

    void GlDevice::destroy(rhi::PipelineId id)
    {
        GlPipeline p;
        pipelines.remove(id, p);
    }

    rhi::ComputePipelineId GlDevice::create_pipeline(const rhi::ComputePipelineDesc& desc)
    {
        GlShader* s = shaders.get(desc.shader);
        if (!s || !s->compute)
            return {};
        return computePipelines.add({s->program});
    }

    void GlDevice::destroy(rhi::ComputePipelineId id)
    {
        GlComputePipeline p;
        computePipelines.remove(id, p);
    }

    void GlDevice::add_chunk(FrameRing& ring, std::uint64_t minBytes)
    {
        std::uint64_t cap = initial_ring_bytes;
        if (!ring.chunks.empty())
            cap = ring.chunks.back().capacity * 2;
        while (cap < minBytes)
            cap *= 2;

        TransientChunk c;
        c.capacity = cap;
        c.staging = std::make_unique<byte[]>(size_t(cap));
        glCreateBuffers(1, &c.name);
        glNamedBufferStorage(c.name, GLsizeiptr(cap), nullptr, GL_DYNAMIC_STORAGE_BIT);
        GlBuffer b;
        b.name = c.name;
        b.size = cap;
        b.transientRing = int(&ring - rings.data());
        b.transientChunk = int(ring.chunks.size());
        c.buffer = buffers.add(std::move(b));
        ring.chunks.push_back(std::move(c));
    }

    void GlDevice::release_ring(FrameRing& ring)
    {
        for (TransientChunk& c : ring.chunks)
            destroy(c.buffer);
        ring.chunks.clear();
    }

    rhi::TransientAlloc GlDevice::allocate_transient(std::uint64_t bytes, rhi::BufferUsage usage)
    {
        const std::uint64_t align = rhi::has_flag(usage, rhi::BufferUsage::Uniform)   ? deviceCaps.uniformAlignment
                                    : rhi::has_flag(usage, rhi::BufferUsage::Storage) ? deviceCaps.storageAlignment
                                                                                      : 16;
        FrameRing& ring = rings[ringIndex];
        if (ring.chunks.empty())
            add_chunk(ring, bytes);
        TransientChunk* c = &ring.chunks.back();
        std::uint64_t offset = align_up(c->used, align);
        if (offset + bytes > c->capacity)
        {
            add_chunk(ring, bytes);
            c = &ring.chunks.back();
            offset = 0;
        }
        c->used = offset + std::max<std::uint64_t>(bytes, 1);
        return {c->buffer, offset, c->staging.get() + offset};
    }

    void GlDevice::flush_transient(GlBuffer& b)
    {
        if (b.transientChunk < 0 || b.transientRing != int(ringIndex))
            return;
        TransientChunk& c = rings[ringIndex].chunks[size_t(b.transientChunk)];
        if (c.used <= c.flushed)
            return;
        glNamedBufferSubData(c.name, GLintptr(c.flushed), GLsizeiptr(c.used - c.flushed), c.staging.get() + c.flushed);
        c.flushed = c.used;
    }

    u32 GlDevice::create_timestamp()
    {
        GLuint q = 0;
        glGenQueries(1, &q);
        return q;
    }

    void GlDevice::destroy_timestamp(u32 query)
    {
        GLuint q = query;
        glDeleteQueries(1, &q);
    }

    bool GlDevice::timestamp_value(u32 query, std::uint64_t& nanoseconds)
    {
        GLuint64 v = 0;
        glGetQueryObjectui64v(query, GL_QUERY_RESULT, &v);
        nanoseconds = v;
        return true;
    }

    void GlDevice::resize(u32 width, u32 height)
    {
        swapWidth = std::max<u32>(width, 1);
        swapHeight = std::max<u32>(height, 1);
        GlTexture& sc = textures.at(swapchain);
        sc.width = swapWidth;
        sc.height = swapHeight;
    }

    void GlDevice::submit() { glFlush(); }

    void GlDevice::present()
    {
        copy_changed();
        SDL_GL_SwapWindow(window);
        fences.emplace_back(serial, glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0));
        ++serial;
        while (fences.size() > 8)
        {
            glDeleteSync(fences.front().second);
            completed = std::max(completed, fences.front().first);
            fences.pop_front();
        }

        ringIndex = (ringIndex + 1) % u32(rings.size());
        FrameRing& ring = rings[ringIndex];
        if (ring.chunks.size() > 1)
        {
            std::uint64_t total = 0;
            for (const TransientChunk& c : ring.chunks)
                total += c.capacity;
            release_ring(ring);
            add_chunk(ring, total);
        }
        for (TransientChunk& c : ring.chunks)
            c.used = c.flushed = 0;
        cmd.reset_state();
    }

    void GlDevice::wait_idle()
    {
        glFinish();
        completed = serial - 1;
    }

    std::uint64_t GlDevice::completed_serial()
    {
        while (!fences.empty())
        {
            const GLenum s = glClientWaitSync(fences.front().second, 0, 0);
            if (s != GL_ALREADY_SIGNALED && s != GL_CONDITION_SATISFIED)
                break;
            completed = std::max(completed, fences.front().first);
            glDeleteSync(fences.front().second);
            fences.pop_front();
        }
        return completed;
    }

    void GlDevice::imgui_new_frame()
    {
        if (!imguiReady)
        {
            ImGui_ImplOpenGL3_Init("#version 450");
            imguiReady = true;
        }
        ImGui_ImplOpenGL3_NewFrame();
    }

    void GlDevice::imgui_render(rhi::TextureId target)
    {
        ImGui::Render();
        rhi::RenderPassDesc pass;
        pass.colorCount = 1;
        pass.colors[0].texture = target;
        pass.colors[0].load = rhi::LoadOp::Load;
        cmd.begin_render_pass(pass);
        if (const GlTexture* t = textures.get(target); t && (t->swapchain || is_srgb(t->format)))
            debug::linearize_ui(*ImGui::GetDrawData());
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        cmd.end_render_pass();
        cmd.reset_state();
    }

    std::uint64_t GlDevice::imgui_texture(rhi::TextureId id)
    {
        GlTexture* t = textures.get(id);
        return t && t->type == rhi::TextureType::Tex2D ? t->name : 0;
    }

    void GlDevice::forget_framebuffers(GLuint texture)
    {
        std::erase_if(framebuffers,
                      [&](const FramebufferEntry& e)
                      {
                          if (std::find(e.key.begin(), e.key.end(), texture) == e.key.end())
                              return false;
                          glDeleteFramebuffers(1, &e.fbo);
                          return true;
                      });
    }

    GLuint GlDevice::framebuffer(const rhi::RenderPassDesc& desc)
    {
        std::vector<GLuint> key;
        for (u32 i = 0; i < desc.colorCount; ++i)
        {
            const GlTexture& t = textures.at(desc.colors[i].texture);
            if (t.swapchain)
                return 0;
            key.insert(key.end(), {t.name, desc.colors[i].mip, desc.colors[i].slice});
        }
        key.push_back(0xFFFFFFFFu);
        if (desc.depth.texture)
            key.push_back(textures.at(desc.depth.texture).name);

        for (const FramebufferEntry& e : framebuffers)
            if (e.key == key)
                return e.fbo;

        GLuint fbo = 0;
        glCreateFramebuffers(1, &fbo);
        std::vector<GLenum> drawBuffers;
        for (u32 i = 0; i < desc.colorCount; ++i)
        {
            const GlTexture& t = textures.at(desc.colors[i].texture);
            if (t.type == rhi::TextureType::Cube)
                glNamedFramebufferTextureLayer(fbo, GL_COLOR_ATTACHMENT0 + i, t.name, GLint(desc.colors[i].mip),
                                               GLint(desc.colors[i].slice));
            else
                glNamedFramebufferTexture(fbo, GL_COLOR_ATTACHMENT0 + i, t.name, GLint(desc.colors[i].mip));
            drawBuffers.push_back(GL_COLOR_ATTACHMENT0 + i);
        }
        if (desc.depth.texture)
        {
            const GlTexture& t = textures.at(desc.depth.texture);
            glNamedFramebufferTexture(fbo, attachment_point(t.format), t.name, 0);
        }
        if (drawBuffers.empty())
            glNamedFramebufferDrawBuffer(fbo, GL_NONE);
        else
            glNamedFramebufferDrawBuffers(fbo, GLsizei(drawBuffers.size()), drawBuffers.data());

        const GLenum status = glCheckNamedFramebufferStatus(fbo, GL_FRAMEBUFFER);
        if (status != GL_FRAMEBUFFER_COMPLETE)
        {
            glDeleteFramebuffers(1, &fbo);
            throw std::runtime_error(std::format("render target is incomplete (0x{:x})", status));
        }
        framebuffers.push_back({std::move(key), fbo});
        return fbo;
    }

    GLuint GlDevice::framebuffer_for(const rhi::TextureRegion& region)
    {
        const GlTexture& t = textures.at(region.texture);
        if (t.swapchain)
            return 0;
        rhi::RenderPassDesc d;
        if (is_depth_format(t.format))
            d.depth.texture = region.texture;
        else
        {
            d.colorCount = 1;
            d.colors[0].texture = region.texture;
            d.colors[0].mip = region.mip;
            d.colors[0].slice = region.slice;
        }
        return framebuffer(d);
    }
}
