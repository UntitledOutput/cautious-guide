#include "graphics/render.hpp"

#include <algorithm>
#include <glad/glad.h>
#include <utility>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>



namespace
{
    constexpr u32 initial_vertex_cap = 1 << 16;
    constexpr u32 initial_index_cap = 1 << 18;

    constexpr GLuint material_binding = 0;
    constexpr GLuint camera_binding = 1;
    constexpr GLuint object_binding = 2;
    constexpr GLuint scene_binding = 5;

    struct AttribInfo
    {
        VertexFormat flag;
        GLint components;
        GLuint offset;
        bool is_int = false;
    };

    
    constexpr AttribInfo attribs[] = {
        {VertexFormat::Position, 3, offsetof(Vertex, position)},
        {VertexFormat::Normal, 3, offsetof(Vertex, normal)},
        {VertexFormat::UV0, 2, offsetof(Vertex, uv0)},
        {VertexFormat::Joints,4, offsetof(Vertex, joints), true},
        {VertexFormat::Weights,4, offsetof(Vertex, weights)},
        {VertexFormat::UV1, 2, offsetof(Vertex, uv1)}
    };

    constexpr GLuint joint_binding = 3;
    constexpr GLuint params_binding = 3; 
    constexpr GLuint instance_binding = 4; 
    constexpr GLuint first_user_ssbo_binding = 5;


    struct ObjectData
    {
        math::mat4 model;
        u32 jointOffset;
        u32 jointCount;
        u32 pad[2];
    };

    uint make_buffer(GLsizeiptr bytes)
    {
        uint buf = 0;
        glGenBuffers(1, &buf);
        glBindBuffer(GL_COPY_WRITE_BUFFER, buf);
        glBufferStorage(GL_COPY_WRITE_BUFFER, bytes, nullptr, GL_DYNAMIC_STORAGE_BIT);
        return buf;
    }

    uint make_shader(GLenum type,const char* src) {
        uint shader = glCreateShader(type);
        glShaderSource(shader, 1, &src, NULL);
        glCompileShader(shader);

        GLint ok = 0;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
        if (!ok)
        {
            GLint len = 0;
            glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &len);
            std::string log(size_t(std::max(len, 1)), '\0');
            glGetShaderInfoLog(shader, len, nullptr, log.data());
           throw_error(std::format("[shader] {} compile failed:\n{}\n",
                         type == GL_VERTEX_SHADER         ? "vertex"
                             : type == GL_FRAGMENT_SHADER ? "fragment"
                                                          : "compute",
                         log.c_str()));
        }
        return shader;
    }

    uint make_program(uint* shaders, int shader_count) {
        uint program = glCreateProgram();

        for (int i = 0; i < shader_count; i++) {
            glAttachShader(program,shaders[i]);
        }

        glLinkProgram(program);

        
        GLint ok = 0;
        glGetProgramiv(program, GL_LINK_STATUS, &ok);
        if (!ok)
        {
            GLint len = 0;
            glGetProgramiv(program, GL_INFO_LOG_LENGTH, &len);
            std::string log(size_t(std::max(len, 1)), '\0');
            glGetProgramInfoLog(program, len, nullptr, log.data());
            throw_error(std::format("[shader] link failed:\n{}\n", log.c_str()));
        }

        for (int i = 0; i < shader_count; i++) {
            glDeleteShader(shaders[i]);
        }


        return program;
    }

    uint make_compute_shader(const graphics::ComputeShaderDescriptor& c) {
        uint shader = make_shader(GL_COMPUTE_SHADER, c.computeSource.c_str());
        return make_program(&shader, 1);
    }

    uint make_texture(const graphics::TextureDescriptor& d, GLenum& internalOut)
    { 
        GLenum internal = GL_RGBA8;
        switch (d.format)
        {
        case GL_RED: internal = GL_R8; break;
        case GL_RG: internal = GL_RG8; break;
        case GL_RGB: internal = d.sRGB ? GL_SRGB8 : GL_RGB8; break;
        case GL_RGBA: internal = d.sRGB ? GL_SRGB8_ALPHA8 : GL_RGBA8; break;
        }
        if (d.internalFormat)
            internal = d.internalFormat;
        internalOut = internal;

        uint tex = 0;
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

        if (d.is_storage)
        {
            if (d.sRGB && !d.internalFormat)
                throw_error("sRGB formats can't be used as storage images");
            glTexStorage2D(GL_TEXTURE_2D, 1, internal, d.width, d.height);
            if (d.has_data && !d.data.empty())
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, d.width, d.height, d.format, GL_UNSIGNED_BYTE, d.data.data());
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            return tex;
        }

        glTexImage2D(GL_TEXTURE_2D, 0, GLint(internal), d.width, d.height, 0, d.format, GL_UNSIGNED_BYTE, (d.has_data && !d.data.empty()) ? d.data.data() : NULL);
        if (d.generate_mips) 
            glGenerateMipmap(GL_TEXTURE_2D);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, d.generate_mips ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        return tex;
    }


    uint make_attachment(int width, int height, GLenum internal)
    {
        uint tex = 0;
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexStorage2D(GL_TEXTURE_2D, 1, internal, width, height);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        return tex;
    }

    void apply_state(const graphics::RenderState& s, graphics::RenderState& cur, bool force)
    {
        if (force || s.blend != cur.blend)
        {
            if (s.blend)
            {
                glEnable(GL_BLEND);
                glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            }
            else
                glDisable(GL_BLEND);
            if (s.decal)
            {
                glEnable(GL_POLYGON_OFFSET_FILL);
                glPolygonOffset(-1.0f, -4.0f);
            }
            else
                glDisable(GL_POLYGON_OFFSET_FILL);
        }
        if (force || s.cullBack != cur.cullBack)
            s.cullBack ? glEnable(GL_CULL_FACE) : glDisable(GL_CULL_FACE);
        if (force || s.depthWrite != cur.depthWrite)
            glDepthMask(s.depthWrite ? GL_TRUE : GL_FALSE);
        if (force || s.wireframe != cur.wireframe)
            glPolygonMode(GL_FRONT_AND_BACK,s.wireframe ? GL_LINE : GL_FILL);
        cur = s;
    }

    
    uint grow_buffer(uint old, GLsizeiptr usedBytes, GLsizeiptr newBytes)
    {
        uint buf = make_buffer(newBytes);
        glBindBuffer(GL_COPY_READ_BUFFER, old);
        glCopyBufferSubData(GL_COPY_READ_BUFFER, GL_COPY_WRITE_BUFFER, 0, 0, usedBytes);
        glDeleteBuffers(1, &old);
        return buf;
    }

    void upload(uint buf, GLintptr offset, GLsizeiptr bytes, const void* data)
    {
        glBindBuffer(GL_COPY_WRITE_BUFFER, buf);
        glBufferSubData(GL_COPY_WRITE_BUFFER, offset, bytes, data);
    }

    u32 grow_cap(u32 cap, u32 needed)
    {
        while (cap < needed)
            cap *= 2;
        return cap;
    }


    u32 gl_type_size(GLenum type)
    {
        switch (type)
        {
            case GL_FLOAT: case GL_INT: case GL_UNSIGNED_INT: case GL_BOOL:
                return 4;
            case GL_FLOAT_VEC2: case GL_INT_VEC2: case GL_UNSIGNED_INT_VEC2:
                return 8;
            case GL_FLOAT_VEC3: case GL_INT_VEC3: case GL_UNSIGNED_INT_VEC3:
                return 12;
            case GL_FLOAT_VEC4: case GL_INT_VEC4: case GL_UNSIGNED_INT_VEC4:
                return 16;
            case GL_FLOAT_MAT4:
                return 64;
            default:
                return 0;
        }
    }


    bool is_sampler(GLenum type)
    {
        return type == GL_SAMPLER_2D || type == GL_SAMPLER_2D_ARRAY || type == GL_SAMPLER_CUBE;
    }

    bool is_image(GLenum type)
    {
        switch (type)
        {
            case GL_IMAGE_2D: case GL_IMAGE_3D: case GL_IMAGE_2D_ARRAY: case GL_IMAGE_CUBE:
            case GL_INT_IMAGE_2D: case GL_UNSIGNED_INT_IMAGE_2D:
                return true;
            default:
                return false;
        }
    }


    std::string resource_name(uint program, GLenum iface, GLuint index, GLint len)
    {
        std::string name(len, '\0');
        glGetProgramResourceName(program, iface, index, len, nullptr, name.data());
        name.resize(len - 1);
        return name;
    }

    graphics::ShaderLayout reflect(uint program, const char* paramBlock, GLuint paramBinding)
    {
        graphics::ShaderLayout layout;

        GLuint block = glGetProgramResourceIndex(program, GL_UNIFORM_BLOCK, paramBlock);
        if (block != GL_INVALID_INDEX)
        {
            glUniformBlockBinding(program, block, paramBinding);

            const GLenum blockProps[] = {GL_BUFFER_DATA_SIZE, GL_NUM_ACTIVE_VARIABLES};
            GLint blockInfo[2];
            glGetProgramResourceiv(program, GL_UNIFORM_BLOCK, block, 2, blockProps, 2, nullptr, blockInfo);
            layout.blockSize = u32(blockInfo[0]);

            std::vector<GLint> vars(blockInfo[1]);
            const GLenum activeVars = GL_ACTIVE_VARIABLES;
            glGetProgramResourceiv(program, GL_UNIFORM_BLOCK, block, 1, &activeVars, GLsizei(vars.size()), nullptr,
                                   vars.data());

            for (GLint v : vars)
            {
                const GLenum props[] = {GL_OFFSET, GL_TYPE, GL_NAME_LENGTH};
                GLint info[3];
                glGetProgramResourceiv(program, GL_UNIFORM, v, 3, props, 3, nullptr, info);
                layout.params[resource_name(program, GL_UNIFORM, v, info[2])] = {u32(info[0]), gl_type_size(info[1]),
                                                                                 u32(info[1])};
            }
        }

        auto bind_block = [&](const char* name, GLuint binding)
        {
            GLuint idx = glGetProgramResourceIndex(program, GL_UNIFORM_BLOCK, name);
            if (idx != GL_INVALID_INDEX)
                glUniformBlockBinding(program, idx, binding);
        };
        bind_block("Camera", camera_binding);
        bind_block("Object", object_binding);
        bind_block("Scene", scene_binding);
        
        GLint maxSsbo = 0;
        glGetIntegerv(GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS, &maxSsbo);

        GLint ssboCount = 0;
        glGetProgramInterfaceiv(program, GL_SHADER_STORAGE_BLOCK, GL_ACTIVE_RESOURCES, &ssboCount);
        GLuint nextSsbo = first_user_ssbo_binding;
        for (GLint i = 0; i < ssboCount; ++i)
        {
            const GLenum prop = GL_NAME_LENGTH;
            GLint len = 0;
            glGetProgramResourceiv(program, GL_SHADER_STORAGE_BLOCK, GLuint(i), 1, &prop, 1, nullptr, &len);
            std::string name = resource_name(program, GL_SHADER_STORAGE_BLOCK, GLuint(i), len);

            GLuint binding;
            if (name == "Joints")
                binding = joint_binding;
            else if (name == "Instances")
                binding = instance_binding;
            else
                binding = nextSsbo++;

            if (GLint(binding) >= maxSsbo)
                throw_error("shader uses more storage blocks than the GPU Fhas bindings");

            glShaderStorageBlockBinding(program, GLuint(i), binding);
            layout.storageBlocks[std::move(name)] = binding;
        }

        
        GLint count = 0;
        glGetProgramInterfaceiv(program, GL_UNIFORM, GL_ACTIVE_RESOURCES, &count);
        u32 unit = 0, imageUnit = 0;
        for (GLint i = 0; i < count; ++i)
        {
            const GLenum props[] = {GL_TYPE, GL_BLOCK_INDEX, GL_LOCATION, GL_NAME_LENGTH};
            GLint info[4];
            glGetProgramResourceiv(program, GL_UNIFORM, i, 4, props, 4, nullptr, info);
            if (info[1] != -1)
                continue;

            if (is_sampler(info[0]))
            {
                glProgramUniform1i(program, info[2], GLint(unit));
                layout.samplers[resource_name(program, GL_UNIFORM, i, info[3])] = unit++;
            }
            else if (is_image(info[0]))
            {
                glProgramUniform1i(program, info[2], GLint(imageUnit));
                layout.images[resource_name(program, GL_UNIFORM, i, info[3])] = imageUnit++;
            }
        }

        return layout;
    }


} 

using namespace graphics;

GpuShader::~GpuShader() { glDeleteProgram(handle); }
GpuShader::GpuShader(GpuShader&& o) noexcept : layout(std::move(o.layout)), handle(std::exchange(o.handle, 0)) {}

GpuShader& GpuShader::operator=(GpuShader&& o) noexcept
{
    if (this != &o)
    {
        glDeleteProgram(handle);
        handle = std::exchange(o.handle, 0);
        layout = std::move(o.layout);
    }
    return *this;
}
GpuShader::GpuShader(u32 handle) : handle(handle) { }


RenderMgr::RenderMgr(const RenderConfiguration& cfg)
{
    drawCalls.reserve(1024);

    GLint align = 0;
    glGetIntegerv(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, &align);
    materialStride = std::max<u32>(1024, u32(align));

    cameraBuffer = make_buffer(sizeof(CameraData));
    glBindBufferBase(GL_UNIFORM_BUFFER, camera_binding, cameraBuffer);

    sceneBuffer = make_buffer(sizeof(SceneLighting));
    glBindBufferBase(GL_UNIFORM_BUFFER, scene_binding, sceneBuffer);

    auto solid = [&](byte r, byte g, byte b)
    {
        const byte px[4] = {r, g, b, 255};
        return create_texture({1, 1, px, GL_RGBA});
    };
    whiteTexture = solid(255, 255, 255); 
    blackTexture = solid(0, 0, 0);
    normalTexture = solid(128, 128, 255);
    sceneColorTexture = create_texture({1, 1, {}, GL_RGBA, true, false, false});
    glEnable(GL_FRAMEBUFFER_SRGB);

    GLint g[3];
    for (GLuint i = 0; i < 3; ++i)
        glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_COUNT, i, &g[i]);
    maxGroups = {u32(g[0]), u32(g[1]), u32(g[2])};


    glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
    blackCube = create_cubemap(1);
    const float zero[4] = {0, 0, 0, 0};
    glClearTexImage(textures[blackCube].handle, 0, GL_RGBA, GL_FLOAT, zero);
}

RenderMgr::~RenderMgr()
{
    for (auto& entry : pools)
    {
        FormatPool& pool = entry.second;
        glDeleteVertexArrays(1, &pool.vao);
        glDeleteBuffers(1, &pool.vbo);
        glDeleteBuffers(1,&pool.ibo);
    }

    for (GpuBuffer& b : buffers)
        glDeleteBuffers(1, &b.handle);
    glDeleteBuffers(1, &computeParamsBuffer);

}

void RenderMgr::copy_scene_color(int x, int y, int w, int h, uint internalFormat)
{
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, textures[sceneColorTexture].handle);
    if (w != sceneColorW || h != sceneColorH || internalFormat != sceneColorFormat)
    {
        glTexImage2D(GL_TEXTURE_2D, 0, internalFormat, w, h, 0, GL_RGBA,
                     internalFormat == GL_RGBA16F ? GL_HALF_FLOAT : GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        sceneColorW = w;
        sceneColorH = h;
        sceneColorFormat = internalFormat;
    }
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, x, y, w, h);
}

void RenderMgr::set_post_shaders(ShaderHandle bright, ShaderHandle blur, ShaderHandle composite)
{
    postBright = bright;
    postBlur = blur;
    postComposite = composite;
    if (!postVao)
        glGenVertexArrays(1, &postVao);
}

void RenderMgr::ensure_post_targets(int w, int h)
{
    if (hdrTarget != invalid_handle && w == postW && h == postH)
        return;
    const int hw = std::max(1, w / 2), hh = std::max(1, h / 2);
    hdrTarget = create_render_target({w, h, {GL_RGBA16F}, GL_DEPTH_COMPONENT32F, {0.1f, 0.1f, 0.12f, 1.0f}});
    bloomA = create_render_target({hw, hh, {GL_RGBA16F}, 0, {0, 0, 0, 0}});
    bloomB = create_render_target({hw, hh, {GL_RGBA16F}, 0, {0, 0, 0, 0}});
    dofA = create_render_target({hw, hh, {GL_RGBA16F}, 0, {0, 0, 0, 0}});
    dofB = create_render_target({hw, hh, {GL_RGBA16F}, 0, {0, 0, 0, 0}});
    for (RenderTargetHandle t : {hdrTarget, bloomA, bloomB, dofA, dofB})
    {
        glBindTexture(GL_TEXTURE_2D, textures[targets[t].colors[0]].handle);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    }
    if (lum64 == invalid_handle)
    {
        lum64 = create_render_target({64, 64, {GL_RGBA16F}, 0, {0, 0, 0, 0}});
        lum16 = create_render_target({16, 16, {GL_RGBA16F}, 0, {0, 0, 0, 0}});
        lum4 = create_render_target({4, 4, {GL_RGBA16F}, 0, {0, 0, 0, 0}});
        lum1 = create_render_target({1, 1, {GL_RGBA16F}, 0, {0, 0, 0, 0}});
        expA = create_render_target({1, 1, {GL_RGBA32F}, 0, {0, 0, 0, 0}});
        expB = create_render_target({1, 1, {GL_RGBA32F}, 0, {0, 0, 0, 0}});
        expReset = true;
    }
    postW = w;
    postH = h;
}

void RenderMgr::bind_main_target(const int* vp)
{
    if (postActive)
    {
        const GpuRenderTarget& t = targets[hdrTarget];
        glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
        glViewport(0, 0, t.width, t.height);
        glDepthMask(GL_TRUE);
        glClearBufferfv(GL_COLOR, 0, &t.clearColor.x);
        const float one = 1.0f;
        glClearBufferfv(GL_DEPTH, 0, &one);
    }
    else
    {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(vp[0], vp[1], vp[2], vp[3]);
    }
}

void RenderMgr::run_post(const int* vp)
{
    const auto use = [&](ShaderHandle h)
    {
        const uint p = shaders[h].handle;
        glUseProgram(p);
        return p;
    };
    const auto bind_tex = [&](uint unit, TextureHandle t)
    {
        glActiveTexture(GL_TEXTURE0 + unit);
        glBindTexture(GL_TEXTURE_2D, textures[t].handle);
    };
    const auto draw_to = [&](RenderTargetHandle t)
    {
        const GpuRenderTarget& rt = targets[t];
        glBindFramebuffer(GL_FRAMEBUFFER, rt.fbo);
        glViewport(0, 0, rt.width, rt.height);
    };

    const auto blur = [&](TextureHandle src, RenderTargetHandle tmp, RenderTargetHandle dst, int iterations)
    {
        const uint p = use(postBlur);
        glUniform1i(glGetUniformLocation(p, "uSource"), 0);
        const GLint dir = glGetUniformLocation(p, "uDirection");
        TextureHandle in = src;
        for (int i = 0; i < iterations; ++i)
        {
            draw_to(tmp);
            bind_tex(0, in);
            glUniform2f(dir, 1.0f, 0.0f);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            draw_to(dst);
            bind_tex(0, targets[tmp].colors[0]);
            glUniform2f(dir, 0.0f, 1.0f);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            in = targets[dst].colors[0];
        }
    };

    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glBindVertexArray(postVao);

    const TextureHandle sceneTex = targets[hdrTarget].colors[0];
    const bool doBloom = post_.bloom && post_.bloomIntensity > 0.0f;

    if (doBloom)
    {
        draw_to(bloomA);
        const uint p = use(postBright);
        glUniform1i(glGetUniformLocation(p, "uSource"), 0);
        glUniform1f(glGetUniformLocation(p, "uThreshold"), post_.bloomThreshold);
        bind_tex(0, sceneTex);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        blur(targets[bloomA].colors[0], bloomB, bloomA, std::max(1, post_.bloomIterations));
    }
    if (post_.dof)
        blur(sceneTex, dofA, dofB, 2);

    TextureHandle exposureTex = whiteTexture;
    if (postLum != invalid_handle && postAdapt != invalid_handle)
    {
        const auto now = std::chrono::steady_clock::now();
        float dt =
            lastPostTime.time_since_epoch().count() ? std::chrono::duration<float>(now - lastPostTime).count() : 0.0f;
        lastPostTime = now;
        dt = std::clamp(dt, 0.0f, 0.25f);

        const uint lp = use(postLum);
        glUniform1i(glGetUniformLocation(lp, "uSource"), 0);
        const GLint firstLoc = glGetUniformLocation(lp, "uFirst");
        const GLint sizeLoc = glGetUniformLocation(lp, "uDstSize");
        TextureHandle src = sceneTex;
        int first = 1;
        for (RenderTargetHandle t : {lum64, lum16, lum4, lum1})
        {
            draw_to(t);
            bind_tex(0, src);
            glUniform1i(firstLoc, first);
            glUniform2f(sizeLoc, float(targets[t].width), float(targets[t].height));
            glDrawArrays(GL_TRIANGLES, 0, 3);
            src = targets[t].colors[0];
            first = 0;
        }

        const RenderTargetHandle prev = expFlip ? expB : expA;
        const RenderTargetHandle next = expFlip ? expA : expB;
        expFlip = !expFlip;
        const uint ap = use(postAdapt);
        draw_to(next);
        bind_tex(0, targets[lum1].colors[0]);
        bind_tex(1, targets[prev].colors[0]);
        glUniform1i(glGetUniformLocation(ap, "uAvg"), 0);
        glUniform1i(glGetUniformLocation(ap, "uPrev"), 1);
        const float blend = expReset ? 1.0f : 1.0f - std::exp(-dt * post_.exposureSpeed);
        expReset = false;
        glUniform4f(glGetUniformLocation(ap, "uParams"), post_.exposureRefLuminance, post_.exposureRefValue,
                    post_.exposureStrength, blend);
        glUniform2f(glGetUniformLocation(ap, "uRange"), post_.exposureMin, post_.exposureMax);
        glUniform1f(glGetUniformLocation(ap, "uFixed"), post_.autoExposure ? 0.0f : post_.exposure);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        exposureTex = targets[next].colors[0];
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(vp[0], vp[1], vp[2], vp[3]);
    const uint p = use(postComposite);
    glUniform1i(glGetUniformLocation(p, "uScene"), 0);
    glUniform1i(glGetUniformLocation(p, "uBloom"), 1);
    glUniform1i(glGetUniformLocation(p, "uDof"), 2);
    glUniform1i(glGetUniformLocation(p, "uDepth"), 3);
    glUniform4f(glGetUniformLocation(p, "uPost"), doBloom ? post_.bloomIntensity : 0.0f, post_.dof ? 1.0f : 0.0f,
                post_.dofStart, post_.dofEnd);
    glUniform1f(glGetUniformLocation(p, "uDofLevel"), post_.dofLevel);
    const auto curve = globalTextures.find("ccCurve");
    bind_tex(4, curve != globalTextures.end() ? curve->second : whiteTexture);
    glUniform1i(glGetUniformLocation(p, "ccCurve"), 4);
    bind_tex(5, exposureTex);
    glUniform1i(glGetUniformLocation(p, "uExposure"), 5);
    bind_tex(0, sceneTex);
    bind_tex(1, targets[bloomA].colors[0]);
    bind_tex(2, targets[dofB].colors[0]);
    bind_tex(3, targets[hdrTarget].depth);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    glBindVertexArray(0);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
}

u32 RenderMgr::push_joints(std::span<const math::mat4> joints)
{
    const u32 offset = u32(jointStaging.size());
    jointStaging.insert(jointStaging.end(), joints.begin(), joints.end());
    return offset;
}

ShaderHandle RenderMgr::create_shader(const ShaderDescriptor& descriptor) {

    uint* _shaders = new uint[2]; 
    _shaders[0] = make_shader(GL_VERTEX_SHADER,descriptor.vertexSource.c_str());
    _shaders[1] = make_shader(GL_FRAGMENT_SHADER,descriptor.fragmentSource.c_str());
    
    GpuShader shader(make_program(_shaders, 2));
    shader.layout = reflect(shader.handle, "Material", material_binding);
    if (shader.layout.blockSize > materialStride)
        throw_error("material block is bigger than the material stride");
    shaders.push_back(std::move(shader));

    return ShaderHandle(shaders.size() - 1);
}

MaterialHandle RenderMgr::create_material(const ShaderHandle& handle)
{
    const ShaderLayout& layout = shaders[handle].layout;
    const u32 index = u32(materials.size());

    if (index >= materialCap)
    {
        const u32 cap = materialCap ? materialCap* 2 : 256;
        materialBuffer = materialBuffer
            ? grow_buffer(materialBuffer, materialCap * materialStride, cap * materialStride)
            : make_buffer(cap * materialStride);
        materialCap = cap;
    }

    Material m{};
    m.shader = handle;
    m.params.resize(layout.blockSize);
    m.textures.resize(layout.samplers.size(), 0);

    for (const auto& [name, unit] : layout.samplers)
        m.textures[unit] = default_texture(name);

    m.gpuOffset = index * materialStride;
    materials.push_back(std::move(m));

    return MaterialHandle(index);
}
MaterialHandle RenderMgr::clone_material(MaterialHandle src)
{
    const u32 shader = materials[src].shader;
    const MaterialHandle h = create_material(shader);
    const Material& s = materials[src];
    Material& m = materials[h];
    m.state = s.state;
    m.params = s.params;
    m.textures = s.textures;
    m.dirty = true;
    return h;
}

MeshHandle RenderMgr::create_mesh(const MeshDescriptor& descriptor)
{
    if (descriptor.vertices.empty() || descriptor.indices.empty())
        throw_error("mesh Fhas no vertices or indices");

    FormatPool& pool = get_pool(descriptor.format);

    const u32 vtxCount = u32(descriptor.vertices.size());
    const u32 idxCount = u32(descriptor.indices.size());

    if (pool.vertexCt + vtxCount > pool.vertexCap)
    {
        const u32 cap = grow_cap(pool.vertexCap, pool.vertexCt + vtxCount);
        pool.vbo = grow_buffer(pool.vbo, int(pool.vertexCt) * sizeof(Vertex), GLsizeiptr(cap) * sizeof(Vertex));
        pool.vertexCap = cap;

        glBindVertexArray(pool.vao);
        glBindVertexBuffer(0, pool.vbo, 0, sizeof(Vertex));
        glBindVertexArray(0);
    }

    if (pool.indexCt + idxCount > pool.indexCap)
    {
        const u32 cap = grow_cap(pool.indexCap, pool.indexCt + idxCount);
        pool.ibo = grow_buffer(pool.ibo, GLsizeiptr(pool.indexCt) * sizeof(u32), GLsizeiptr(cap) * sizeof(u32));
        pool.indexCap = cap;

        glBindVertexArray(pool.vao);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, pool.ibo);
        glBindVertexArray(0);
    }

    upload(pool.vbo, GLintptr(pool.vertexCt) * sizeof(Vertex), GLsizeiptr(descriptor.vertices.size_bytes()),
           descriptor.vertices.data());
    upload(pool.ibo, GLintptr(pool.indexCt) * sizeof(u32), GLsizeiptr(descriptor.indices.size_bytes()),
           descriptor.indices.data());

    meshes.push_back({descriptor.format, pool.vertexCt, pool.indexCt, idxCount});

    pool.vertexCt += vtxCount;
    pool.indexCt += idxCount;

    return MeshHandle(meshes.size() - 1);
}

TextureHandle RenderMgr::create_texture(const TextureDescriptor& descriptor)
{
    GLenum internal = 0;
    GpuTexture tex(make_texture(descriptor, internal));
    tex.format = internal;
    textures.push_back(std::move(tex));
    return TextureHandle(textures.size() - 1);
}

RenderTargetHandle RenderMgr::create_render_target(const RenderTargetDescriptor& descriptor)
{
    if (descriptor.colorFormats.empty() && !descriptor.depthFormat)
        throw_error("render target Fhas no attachments");

    uint fbo = 0;
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);

    GpuRenderTarget target(fbo);
    target.width = descriptor.width;
    target.height = descriptor.height;
    target.clearColor = descriptor.clearColor;

    std::vector<GLenum> drawBuffers;
    for (u32 i = 0; i < descriptor.colorFormats.size(); ++i)
    {
        GpuTexture tex(make_attachment(descriptor.width, descriptor.height, descriptor.colorFormats[i]));
        tex.format = descriptor.colorFormats[i];
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0 + i, GL_TEXTURE_2D, tex.handle, 0);
        drawBuffers.push_back(GL_COLOR_ATTACHMENT0 + i);

        textures.push_back(std::move(tex));
        target.colors.push_back(TextureHandle(textures.size() - 1));
    }

    if (descriptor.depthFormat)
    {
        GpuTexture tex(make_attachment(descriptor.width, descriptor.height, descriptor.depthFormat));
        tex.format = descriptor.depthFormat;
        const bool stencil = descriptor.depthFormat == GL_DEPTH24_STENCIL8 || descriptor.depthFormat == GL_DEPTH32F_STENCIL8;
        glFramebufferTexture2D(GL_FRAMEBUFFER, stencil ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D,
                               tex.handle, 0);

        textures.push_back(std::move(tex));
        target.depth = TextureHandle(textures.size() - 1);
    }

    if (drawBuffers.empty())
        glDrawBuffer(GL_NONE);
    else
        glDrawBuffers(GLsizei(drawBuffers.size()), drawBuffers.data());

    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE)
        throw_error(std::format("render target is incomplete (0x{:x})", status));

    targets.push_back(std::move(target));
    return RenderTargetHandle(targets.size() - 1);
}

BufferHandle RenderMgr::create_buffer(const BufferDescriptor& d)
{
    if (d.size == 0)
        throw_error("buffer size is 0");
    if (d.initialData.size() > d.size)
        throw_error("buffer initial data is bigger than the buffer");

    GpuBuffer b;
    b.handle = make_buffer(GLsizeiptr(d.size)); 
    b.size = d.size;
    b.usage = d.usage;

    
    glClearBufferData(GL_COPY_WRITE_BUFFER, GL_R8UI, GL_RED_INTEGER, GL_UNSIGNED_BYTE, nullptr);
    if (!d.initialData.empty())
        upload(b.handle, 0, GLsizeiptr(d.initialData.size()), d.initialData.data());

    buffers.push_back(b);
    return BufferHandle(buffers.size() - 1);
}

void RenderMgr::update_buffer(BufferHandle h, size_t offset, std::span<const byte> data)
{
    if (h >= buffers.size())
        throw_error("buffer doesn't exist");
    if (offset + data.size() > buffers[h].size)
        throw_error("buffer update out of range");
    upload(buffers[h].handle, GLintptr(offset), GLsizeiptr(data.size()), data.data());
}

void RenderMgr::resize_buffer(BufferHandle h, size_t newSize)
{
    GpuBuffer& b = buffers.at(h);
    if (newSize == b.size)
        return;

    const size_t keep = std::min(b.size, newSize);
    b.handle = grow_buffer(b.handle, GLsizeiptr(keep), GLsizeiptr(newSize)); 
    if (newSize > keep)
        glClearBufferSubData(GL_COPY_WRITE_BUFFER, GL_R8UI, GLintptr(keep), GLsizeiptr(newSize - keep),
                             GL_RED_INTEGER, GL_UNSIGNED_BYTE, nullptr);
    b.size = newSize;
}

void RenderMgr::read_buffer(BufferHandle h, size_t offset, std::span<byte> out)
{
    const GpuBuffer& b = buffers.at(h);
    if (offset + out.size() > b.size)
        throw_error("buffer read out of range");

    glMemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);
    glBindBuffer(GL_COPY_READ_BUFFER, b.handle);
    glGetBufferSubData(GL_COPY_READ_BUFFER, GLintptr(offset), GLsizeiptr(out.size()), out.data());
}

ComputeShaderHandle RenderMgr::create_compute_shader(const ComputeShaderDescriptor& descriptor)
{
    GpuShader shader(make_compute_shader(descriptor));
    shader.layout = reflect(shader.handle, "Params", params_binding);
    if (shader.layout.blockSize > materialStride)
        throw_error("compute Params block is bigger than the material stride");

    GLint size[3];
    glGetProgramiv(shader.handle, GL_COMPUTE_WORK_GROUP_SIZE, size);
    for (int i = 0; i < 3; ++i)
        shader.layout.localSize[i] = u32(size[i]);

    compute_shaders.push_back(std::move(shader));
    return ComputeShaderHandle(compute_shaders.size() - 1);
}

ComputeDispatch RenderMgr::make_dispatch(ComputeShaderHandle shader) const
{
    if (shader >= compute_shaders.size())
        throw_error("compute shader doesn't exist");

    ComputeDispatch d;
    d.shader = shader;
    d.params.resize(compute_shaders[shader].layout.blockSize);
    return d;
}

DispatchSize RenderMgr::groups_for(ComputeShaderHandle shader, u32 x, u32 y, u32 z) const
{
    const u32* ls = compute_shaders.at(shader).layout.localSize;
    auto div = [](u32 n, u32 d) { return (n + d - 1) / d; };
    return {div(x, ls[0]), div(y, ls[1]), div(z, ls[2])};
}

void RenderMgr::set_dispatch_buffer(ComputeDispatch& d, std::string_view block, BufferHandle buffer, Access access)
{
    if (buffer >= buffers.size())
        throw_error("buffer doesn't exist");

    const auto& blocks = compute_shaders.at(d.shader).layout.storageBlocks;
    auto it = blocks.find(std::string(block));
    if (it == blocks.end())
        return; 

    d.bindings.push_back({ComputeBinding::Kind::Buffer, it->second, buffer, access});
}

void RenderMgr::set_dispatch_image(ComputeDispatch& d, std::string_view image, TextureHandle texture, Access access)
{
    if (texture >= textures.size())
        throw_error("texture doesn't exist");

    const auto& images = compute_shaders.at(d.shader).layout.images;
    auto it = images.find(std::string(image));
    if (it == images.end())
        return;

    d.bindings.push_back({ComputeBinding::Kind::Image, it->second, texture, access});
}

void RenderMgr::submit_dispatch(ComputeDispatch d)
{
    if (d.shader >= compute_shaders.size())
        throw_error("compute shader doesn't exist");

    const ShaderLayout& layout = compute_shaders[d.shader].layout;
    if (d.params.size() != layout.blockSize)
        throw_error("dispatch params don't match the shader (use make_dispatch)");

    auto bound = [&](ComputeBinding::Kind kind, u32 slot)
    {
        return std::any_of(d.bindings.begin(), d.bindings.end(),
                           [&](const ComputeBinding& b) { return b.kind == kind && b.slot == slot; });
    };
    for (const auto& [name, slot] : layout.storageBlocks)
        if (slot >= first_user_ssbo_binding && !bound(ComputeBinding::Kind::Buffer, slot))
            throw_error(std::format("compute dispatch never bound buffer '{}'", name));
    for (const auto& [name, unit] : layout.images)
        if (!bound(ComputeBinding::Kind::Image, unit))
            throw_error(std::format("compute dispatch never bound image '{}'", name));

    if (d.groups.x > maxGroups.x || d.groups.y > maxGroups.y || d.groups.z > maxGroups.z)
        throw_error("dispatch Fhas more work groups than the GPU allows");

    dispatches.push_back(std::move(d));
}

void RenderMgr::run_dispatches()
{
    if (dispatches.empty())
        return;

    
    const u32 n = u32(dispatches.size());
    if (n > computeParamsCap)
    {
        if (computeParamsBuffer)
            glDeleteBuffers(1, &computeParamsBuffer);
        computeParamsCap = grow_cap(std::max(computeParamsCap, 64u), n);
        computeParamsBuffer = make_buffer(GLsizeiptr(computeParamsCap) * materialStride);
    }

    computeParamsStaging.assign(size_t(n) * materialStride, 0);
    for (u32 i = 0; i < n; ++i)
    {
        const auto& p = dispatches[i].params;
        if (!p.empty())
            std::memcpy(computeParamsStaging.data() + size_t(i) * materialStride, p.data(), p.size());
    }
    upload(computeParamsBuffer, 0, GLsizeiptr(computeParamsStaging.size()), computeParamsStaging.data());

    uint curProgram = 0;
    for (u32 i = 0; i < n; ++i)
    {
        const ComputeDispatch& d = dispatches[i];
        if (d.groups.x == 0 || d.groups.y == 0 || d.groups.z == 0)
            continue;

        const uint program = compute_shaders[d.shader].handle;
        if (program != curProgram)
        {
            glUseProgram(program);
            curProgram = program;
        }

        if (!d.params.empty())
            glBindBufferRange(GL_UNIFORM_BUFFER, params_binding, computeParamsBuffer,
                              GLintptr(i) * materialStride, GLsizeiptr(d.params.size()));

        for (const ComputeBinding& b : d.bindings)
        {
            if (b.kind == ComputeBinding::Kind::Buffer)
            {
                glBindBufferBase(GL_SHADER_STORAGE_BUFFER, b.slot, buffers[b.resource].handle);
            }
            else
            {
                const GLenum access = b.access == Access::Read    ? GL_READ_ONLY
                                    : b.access == Access::Write   ? GL_WRITE_ONLY
                                                                  : GL_READ_WRITE;
                const GpuTexture& t = textures[b.resource];
                glBindImageTexture(b.slot, t.handle, 0, GL_FALSE, 0, access, t.format);
            }
        }

        glDispatchCompute(d.groups.x, d.groups.y, d.groups.z);

        
        
        glMemoryBarrier(GL_ALL_BARRIER_BITS);
    }

    glUseProgram(0);
    dispatches.clear();
}


void RenderMgr::submit_draw_call(const DrawCall& drawCall)
{
    if (drawCall.mesh >= meshes.size() || drawCall.material >= materials.size())
        throw_error("draw call references a mesh or material that doesn't exist");
    if (drawCalls.size() >= cfg.maxDrawCalls)
        return;
    if (drawCall.instanceBuffer != invalid_handle && drawCall.instanceBuffer >= buffers.size())
        throw_error("draw call references an instance buffer that doesn't exist");
    if (drawCall.instanceCount == 0)
        return;


    drawCalls.push_back(drawCall);
}

void RenderMgr::screenshot(std::string filename)
{
    GLint viewport[4];
    glGetIntegerv(GL_VIEWPORT, viewport);

    int x = viewport[0];
    int y = viewport[1];
    int width = viewport[2];
    int height = viewport[3];

    char *data = (char*) malloc((size_t) (width * height * 3)); 

    if (!data)
        return;

    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(x, y, width, height, GL_RGB, GL_UNSIGNED_BYTE, data);

    stbi_flip_vertically_on_write(1); 
    stbi_write_png(filename.c_str(), width, height, 3, data, 0);

    free(data);
}

int RenderMgr::material_int(MaterialHandle h, std::string_view name) const
{
    const Material& m = materials[h];
    const auto& params = shaders[m.shader].layout.params;
    const auto it = params.find(std::string(name));
    if (it == params.end())
        return 0;
    int v = 0;
    std::memcpy(&v, m.params.data() + it->second.offset, sizeof(int));
    return v;
}

bool RenderMgr::reload_shader(ShaderHandle h, const ShaderDescriptor& descriptor, std::string* error)
{
    GpuShader fresh(0);
    try
    {
        uint stages[2] = {make_shader(GL_VERTEX_SHADER, descriptor.vertexSource.c_str()),
                          make_shader(GL_FRAGMENT_SHADER, descriptor.fragmentSource.c_str())};
        fresh = GpuShader(make_program(stages, 2));
        fresh.layout = reflect(fresh.handle, "Material", material_binding);
        if (fresh.layout.blockSize > materialStride)
            throw_error("material block is bigger than the material stride");
    }
    catch (const std::exception& e)
    {
        if (error)
            *error = e.what();
        return false;
    }

    const ShaderLayout& old = shaders[h].layout;
    for (Material& m : materials)
    {
        if (m.shader != h)
            continue;

        // carry values over by name, anything new starts at zero
        std::vector<byte> params(fresh.layout.blockSize, 0);
        for (const auto& [name, info] : fresh.layout.params)
            if (auto it = old.params.find(name); it != old.params.end() && it->second.type == info.type)
                std::memcpy(params.data() + info.offset, m.params.data() + it->second.offset, info.size);

        std::vector<u32> textures(fresh.layout.samplers.size(), 0);
        for (const auto& [name, unit] : fresh.layout.samplers)
        {
            auto it = old.samplers.find(name);
            textures[unit] = it != old.samplers.end() ? m.textures[it->second] : default_texture(name);
        }

        m.params = std::move(params);
        m.textures = std::move(textures);
        m.dirty = true;
    }

    shaders[h] = std::move(fresh);
    return true;
}

bool RenderMgr::reload_compute_shader(ComputeShaderHandle h, const ComputeShaderDescriptor& descriptor,
                                      std::string* error)
{
    GpuShader fresh(0);
    try
    {
        fresh = GpuShader(make_compute_shader(descriptor));
        fresh.layout = reflect(fresh.handle, "Params", params_binding);
        if (fresh.layout.blockSize > materialStride)
            throw_error("compute Params block is bigger than the material stride");
    }
    catch (const std::exception& e)
    {
        if (error)
            *error = e.what();
        return false;
    }

    GLint size[3];
    glGetProgramiv(fresh.handle, GL_COMPUTE_WORK_GROUP_SIZE, size);
    for (int i = 0; i < 3; ++i)
        fresh.layout.localSize[i] = u32(size[i]);

    compute_shaders[h] = std::move(fresh);
    return true;
}

void RenderMgr::flush()
{
    lighting_.postParams.x = (post_.enabled && postComposite != invalid_handle) ? 1.0f : 0.0f;
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE); 
    glClearColor(0.1f, 0.1f, 0.12f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    upload(cameraBuffer, 0, sizeof(CameraData), &camera_);
    upload(sceneBuffer, 0, sizeof(SceneLighting), &lighting_);
    upload_materials();
    std::sort(drawCalls.begin(), drawCalls.end(),
              [this](const DrawCall& a, const DrawCall& b)
              {
                  if (a.target != b.target)
                      return a.target < b.target; 
                  const auto pass = [this](const DrawCall& d)
                  {
                      const RenderState& s = materials[d.material].state;
                      return s.background ? -1 : (s.decal ? 1 : (s.blend ? 2 : (s.sceneColor ? 3 : 0)));
                  };
                  if (const int pa = pass(a), pb = pass(b); pa != pb)
                      return pa < pb;
                  if (a.instanceBuffer != b.instanceBuffer)
                      return a.instanceBuffer < b.instanceBuffer;
                  if (a.material != b.material)
                      return a.material < b.material;
                  return meshes[a.mesh].fmt < meshes[b.mesh].fmt;
              });

    const u32 count = u32(drawCalls.size());
    if (count > objectCap)
    {
        if (objectBuffer)
            glDeleteBuffers(1, &objectBuffer);
        objectCap = grow_cap(std::max(objectCap, 256u), count);
        objectBuffer = make_buffer(GLsizeiptr(objectCap) * materialStride);
    }

    objectStaging.resize(size_t(count) * materialStride);
    for (u32 i = 0; i < count; ++i)
    {
        const ObjectData od{drawCalls[i].model, drawCalls[i].jointOffset, drawCalls[i].jointCount, {}};
        std::memcpy(objectStaging.data() + size_t(i) * materialStride, &od, sizeof(od));
    }
    upload(objectBuffer, 0, GLsizeiptr(objectStaging.size()), objectStaging.data());

    if (!jointStaging.empty())
    {
        const u32 needed = u32(jointStaging.size());
        if (needed > jointCap)
        {
            if (jointBuffer)
                glDeleteBuffers(1, &jointBuffer);
            jointCap = grow_cap(std::max(jointCap, 1024u), needed);
            jointBuffer = make_buffer(GLsizeiptr(jointCap) * sizeof(math::mat4));
        }
        upload(jointBuffer, 0, GLsizeiptr(needed) * sizeof(math::mat4), jointStaging.data());
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, joint_binding, jointBuffer);
    }

    GLint windowViewport[4];
    glGetIntegerv(GL_VIEWPORT, windowViewport);

    postActive = post_.enabled && postComposite != invalid_handle && windowViewport[2] > 0 && windowViewport[3] > 0;
    if (postActive)
        ensure_post_targets(windowViewport[2], windowViewport[3]);

    uint curProgram = 0;
    uint curVao = 0;
    u32 curMaterial = UINT32_MAX;
    u32 curTarget = invalid_handle;
    RenderState curState{};
    bool firstState = true;
    bool dispatched = false;
    bool sceneCopied = false;
    bool mainBound = false;

    for (u32 i = 0; i < count; ++i)
    {
        const DrawCall& dc = drawCalls[i];
        const GpuMesh& mesh = meshes[dc.mesh];

        
        if (dc.target == invalid_handle && !dispatched)
        {
            run_dispatches();
            dispatched = true;
            curProgram = 0;
            bind_main_target(windowViewport);
            mainBound = true;
            curTarget = invalid_handle;
            firstState = true;
        }

        if (dc.target != curTarget)
        {
            const GpuRenderTarget& t = targets[dc.target];
            glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
            glViewport(0, 0, t.width, t.height);

            glDepthMask(GL_TRUE);
            for (u32 c = 0; c < t.colors.size(); ++c)
                glClearBufferfv(GL_COLOR, GLint(c), &t.clearColor.x);
            if (t.depth != invalid_handle)
            {
                const float one = 1.0f;
                glClearBufferfv(GL_DEPTH, 0, &one);
            }

            firstState = true;
            curTarget = dc.target;
        }

        if (dc.target == invalid_handle && !sceneCopied && materials[dc.material].state.sceneColor)
        {
            if (postActive)
                copy_scene_color(0, 0, postW, postH, GL_RGBA16F);
            else
                copy_scene_color(windowViewport[0], windowViewport[1], windowViewport[2], windowViewport[3],
                                 GL_SRGB8_ALPHA8);
            sceneCopied = true;
            curMaterial = UINT32_MAX; // unit 0 got rebound, force the material textures back
        }

        Material& material = materials[dc.material];
        u32 program = shaders[material.shader].handle;
        if (program != curProgram)
        {
            glUseProgram(program);
            curProgram = program;
        }
        if (dc.material != curMaterial || firstState)
        {
            const Material& m = materials[dc.material];

            if (!m.params.empty())
                glBindBufferRange(GL_UNIFORM_BUFFER, material_binding, materialBuffer, m.gpuOffset, m.params.size());

            for (u32 unit = 0; unit < m.textures.size(); ++unit)
            {
                const GpuTexture& t = textures[m.textures[unit]];
                glActiveTexture(GL_TEXTURE0 + unit);
                glBindTexture(t.target, t.handle);
            }

            curMaterial = dc.material; 

            apply_state(m.state, curState, firstState);
            firstState = false;
        }

        const uint vao = pools.at(mesh.fmt).vao;
        if (vao != curVao)
        {
            glBindVertexArray(vao);
            curVao = vao;
        }

        glBindBufferRange(GL_UNIFORM_BUFFER, object_binding, objectBuffer, GLintptr(i) * materialStride,
                          sizeof(ObjectData));

        if (dc.instanceBuffer != invalid_handle)
            glBindBufferBase(GL_SHADER_STORAGE_BUFFER, instance_binding, buffers[dc.instanceBuffer].handle);

        glDrawElementsInstancedBaseVertexBaseInstance(
            GL_TRIANGLES, GLsizei(mesh.idx), GL_UNSIGNED_INT,
            reinterpret_cast<const void*>(std::uintptr_t(mesh.first_idx) * sizeof(u32)),
            GLsizei(dc.instanceCount), GLint(mesh.base_vtx), 0);

    }

    glBindVertexArray(0);

    if (mainBound && postActive)
            run_post(windowViewport);
    else if (curTarget != invalid_handle)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(windowViewport[0], windowViewport[1], windowViewport[2], windowViewport[3]);
    }
    if (!dispatched)
        run_dispatches();
    if (!pendingScreenshot.empty())
    {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(windowViewport[0], windowViewport[1], windowViewport[2], windowViewport[3]);
        screenshot(pendingScreenshot);
        pendingScreenshot.clear();
    }

    if (video.recording())
    {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        video.capture();
    }

    drawCalls.clear();
    jointStaging.clear();
}

TextureHandle RenderMgr::create_cubemap(int size)
{
    const int levels = 1 + int(std::floor(std::log2(float(size))));
    uint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_CUBE_MAP, tex);
    glTexStorage2D(GL_TEXTURE_CUBE_MAP, levels, GL_RGBA16F, size, size);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    for (GLenum wrap : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T, GL_TEXTURE_WRAP_R})
        glTexParameteri(GL_TEXTURE_CUBE_MAP, wrap, GL_CLAMP_TO_EDGE);

    GpuTexture t(tex);
    t.format = GL_RGBA16F;
    t.target = GL_TEXTURE_CUBE_MAP;
    t.size = size;
    textures.push_back(std::move(t));
    return TextureHandle(textures.size() - 1);
}

void RenderMgr::capture_cubemap(TextureHandle cube, math::vec3 position, float zNear, float zFar,
                                const std::function<void()>& submit)
{
    const int size = textures[cube].size;
    if (cubeCaptureTarget == invalid_handle || cubeCaptureSize != size)
    {
        cubeCaptureTarget = create_render_target({size, size, {GL_RGBA16F}, GL_DEPTH_COMPONENT32F, {0, 0, 0, 1}});
        cubeCaptureSize = size;
    }

    static const math::vec3 dirs[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    static const math::vec3 ups[6] = {{0, -1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}, {0, -1, 0}, {0, -1, 0}};

    std::vector<DrawCall> pendingDraws = std::move(drawCalls);
    std::vector<math::mat4> pendingJoints = std::move(jointStaging);
    std::vector<ComputeDispatch> pendingDispatches = std::move(dispatches);
    drawCalls.clear();
    jointStaging.clear();
    dispatches.clear();

    const CameraData saved = camera_;
    const math::mat4 proj = math::perspective(math::radians(90.0f), 1.0f, zNear, zFar);
    const uint src = textures[targets[cubeCaptureTarget].colors[0]].handle;

    for (int f = 0; f < 6; ++f)
    {
        camera_.view = math::look_at(position, position + dirs[f], ups[f]);
        camera_.projection = proj;
        camera_.viewProjection = proj * camera_.view;
        camera_.position = {position.x, position.y, position.z, 1.0f};

        submit();
        for (auto& dc : drawCalls)
            dc.target = cubeCaptureTarget;
        flush();

        glCopyImageSubData(src, GL_TEXTURE_2D, 0, 0, 0, 0, textures[cube].handle, GL_TEXTURE_CUBE_MAP, 0, 0, 0, f, size,
                           size, 1);
    }

    camera_ = saved;
    drawCalls = std::move(pendingDraws);
    jointStaging = std::move(pendingJoints);
    dispatches = std::move(pendingDispatches);

    glBindTexture(GL_TEXTURE_CUBE_MAP, textures[cube].handle);
    glGenerateMipmap(GL_TEXTURE_CUBE_MAP);
}

void RenderMgr::set_global_texture(std::string_view sampler, TextureHandle texture)
{
    globalTextures[std::string(sampler)] = texture;
    for (auto& m : materials)
    {
        const auto& samplers = shaders[m.shader].layout.samplers;
        if (auto it = samplers.find(std::string(sampler)); it != samplers.end())
            m.textures[it->second] = texture;
    }
}

void RenderMgr::render_shadow_map(RenderTargetHandle target, const CameraData& lightView,
                                  const std::function<void()>& submit)
{
    std::vector<DrawCall> pendingDraws = std::move(drawCalls);
    std::vector<math::mat4> pendingJoints = std::move(jointStaging);
    std::vector<ComputeDispatch> pendingDispatches = std::move(dispatches);
    drawCalls.clear();
    jointStaging.clear();
    dispatches.clear();

    const auto bound = globalTextures.find("shadowMap");
    const TextureHandle shadowTex = bound != globalTextures.end() ? bound->second : invalid_handle;
    if (shadowTex != invalid_handle)
        set_global_texture("shadowMap", whiteTexture);

    const CameraData savedCamera = camera_;
    const SceneLighting savedLighting = lighting_;
    camera_ = lightView;
    lighting_.shadowParams.x = 0.0f;

    submit();
    std::erase_if(drawCalls,
                  [&](const DrawCall& dc)
                  {
                      const RenderState& s = materials[dc.material].state;
                      return !dc.castShadow || s.background || s.blend || s.sceneColor || s.decal;
                  });
    if (shadowMaterial != invalid_handle)
        for (auto& dc : drawCalls)
            if (material_int(dc.material, "alpha_test") == 0)
                dc.material = shadowMaterial;
    for (auto& dc : drawCalls)
        dc.target = target;
    flush();

    camera_ = savedCamera;
    lighting_ = savedLighting;
    if (shadowTex != invalid_handle)
        set_global_texture("shadowMap", shadowTex);

    drawCalls = std::move(pendingDraws);
    jointStaging = std::move(pendingJoints);
    dispatches = std::move(pendingDispatches);
}

TextureHandle RenderMgr::default_texture(std::string_view sampler) const
{
    if (auto it = globalTextures.find(std::string(sampler)); it != globalTextures.end())
        return it->second;
    if (sampler.starts_with("env"))
        return blackCube;
    if (sampler.starts_with("_n"))
        return normalTexture;
    if (sampler.starts_with("_e"))
        return blackTexture;
    return whiteTexture;
}

RenderMgr::FormatPool& RenderMgr::get_pool(VertexFormat fmt)
{
    if (auto it = pools.find(fmt); it != pools.end())
        return it->second;

    if (!Fhas(fmt, VertexFormat::Position))
        throw_error("vertex format Fhas no position");
    if (Fhas(fmt, VertexFormat::UV2))
        throw_error("UV2 isn't in Vertex yet");

    FormatPool pool;
    pool.vertexCap = initial_vertex_cap;
    pool.indexCap = initial_index_cap;
    pool.vbo = make_buffer(GLsizeiptr(pool.vertexCap) * sizeof(Vertex));
    pool.ibo = make_buffer(GLsizeiptr(pool.indexCap) * sizeof(u32));

    glGenVertexArrays(1, &pool.vao);
    glBindVertexArray(pool.vao);

    for (GLuint loc = 0; loc < std::size(attribs); ++loc)
    {
        const AttribInfo& a = attribs[loc];
        if (!Fhas(fmt, a.flag))
            continue;

        glEnableVertexAttribArray(loc);
        if (a.is_int)
            glVertexAttribIFormat(loc, a.components, GL_UNSIGNED_SHORT, a.offset);
        else
            glVertexAttribFormat(loc, a.components, GL_FLOAT, GL_FALSE, a.offset);
        glVertexAttribBinding(loc, 0);
    }

    glBindVertexBuffer(0, pool.vbo, 0, sizeof(Vertex));
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, pool.ibo);

    glBindVertexArray(0);

    return pools.emplace(fmt, pool).first->second;
}

void RenderMgr::upload_materials()
{
    for (Material& m : materials)
    {
        if (!m.dirty || m.params.empty())
            continue;
        upload(materialBuffer, m.gpuOffset, GLsizeiptr(m.params.size()), m.params.data());
        m.dirty = false;
    }
}
