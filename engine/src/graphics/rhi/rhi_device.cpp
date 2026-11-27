#include "graphics/rhi/rhi_device.hpp"

#include <memory>
#include <stdexcept>

namespace graphics::gl
{
    std::unique_ptr<rhi::Device> create_device(const rhi::DeviceDesc& desc);
}

namespace graphics::mtl
{
    std::unique_ptr<rhi::Device> create_device(const rhi::DeviceDesc& desc);
}

namespace graphics::rhi
{
    bool Device::available(Backend backend)
    {
        switch (backend)
        {
            case Backend::Auto:
                return available(Backend::OpenGL) || available(Backend::Metal);
            case Backend::OpenGL:
#if defined(GAMBIT_RHI_GL)
                return true;
#else
                return false;
#endif
            case Backend::Metal:
#if defined(GAMBIT_RHI_METAL)
                return true;
#else
                return false;
#endif
        }
        return false;
    }

    Backend Device::resolve(Backend requested)
    {
        if (requested != Backend::Auto)
        {
            if (!available(requested))
                throw std::runtime_error(requested == Backend::OpenGL
                                             ? "the OpenGL renderer isn't available in this build"
                                             : "the Metal renderer isn't available in this build");
            return requested;
        }
#if defined(__APPLE__)
        if (available(Backend::Metal))
            return Backend::Metal;
#endif
        if (available(Backend::OpenGL))
            return Backend::OpenGL;
        if (available(Backend::Metal))
            return Backend::Metal;
        throw std::runtime_error("no renderer backend was built");
    }

    std::unique_ptr<Device> Device::create(const DeviceDesc& desc)
    {
        DeviceDesc resolved = desc;
        resolved.backend = resolve(desc.backend);
        switch (resolved.backend)
        {
#if defined(GAMBIT_RHI_GL)
            case Backend::OpenGL:
                return gl::create_device(resolved);
#endif
#if defined(GAMBIT_RHI_METAL)
            case Backend::Metal:
                return mtl::create_device(resolved);
#endif
            default:
                break;
        }
        throw std::runtime_error("no renderer backend was built");
    }
}
