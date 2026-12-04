// OpenGL graphics backend for Ecstasy.
// Initial skeleton: window/context handling lives in src/unix/opengl.cpp;
// device logic is implemented here as HP2_ENABLE_OPENGL is defined.

#include "indep/inc/Ecstasy.hpp"
#include "indep/inc/NativeRenderSettings.hpp"

#ifdef HP2_ENABLE_OPENGL

namespace hp2 {

struct EcstasyOpenGLDevice::Storage {
    std::uint32_t width{};
    std::uint32_t height{};
    bool vsync{};
    EcstasyTextureFilter textureFilter{EcstasyTextureFilter::Authored};
    EcstasyAntialiasing antialiasing{EcstasyAntialiasing::Off};
    bool sharpScaling{};
    std::uint32_t anisotropy{1};
};

EcstasyOpenGLDevice::EcstasyOpenGLDevice(void* nativeWindow,std::uint32_t width,std::uint32_t height,
    bool vsync,EcstasyTextureFilter textureFilter,EcstasyAntialiasing antialiasing,
    bool sharpScaling,std::uint32_t anisotropy)
    :storage_(std::make_unique<Storage>())
{
    storage_->width=width;
    storage_->height=height;
    storage_->vsync=vsync;
    storage_->textureFilter=textureFilter;
    storage_->antialiasing=antialiasing;
    storage_->sharpScaling=sharpScaling;
    storage_->anisotropy=anisotropy;
    // OpenGL context creation is performed by the host (src/unix/opengl.cpp)
    // before this constructor runs; the device only adopts the existing context.
}

EcstasyOpenGLDevice::~EcstasyOpenGLDevice()=default;

void EcstasyOpenGLDevice::Render(EcstasyFrame& frame)
{
    // OpenGL draw path not yet implemented.
}

bool EcstasyOpenGLDevice::CanRenderPrepared() const noexcept
{
    return false;
}

bool EcstasyOpenGLDevice::RenderPrepared()
{
    return false;
}

void EcstasyOpenGLDevice::InvalidatePrepared() noexcept
{
}

void EcstasyOpenGLDevice::CollectCompletedSunDepth()
{
}

void EcstasyOpenGLDevice::Resize(std::uint32_t width,std::uint32_t height)
{
    storage_->width=width;
    storage_->height=height;
}

void EcstasyOpenGLDevice::ConfigurePresentation(bool vsync)
{
    storage_->vsync=vsync;
}

void EcstasyOpenGLDevice::SetSharpScaling(bool sharp) noexcept
{
    storage_->sharpScaling=sharp;
}

void EcstasyOpenGLDevice::SetLogicalSize(std::uint32_t width,std::uint32_t height)
{
}

std::uint32_t EcstasyOpenGLDevice::Width() const noexcept
{
    return storage_->width;
}

std::uint32_t EcstasyOpenGLDevice::Height() const noexcept
{
    return storage_->height;
}

const void* EcstasyOpenGLDevice::LastFrameStatistics() const noexcept
{
    return nullptr;
}

void EcstasyOpenGLDevice::ReadColorTarget(std::int32_t target)
{
}

} // namespace hp2

#endif // HP2_ENABLE_OPENGL
