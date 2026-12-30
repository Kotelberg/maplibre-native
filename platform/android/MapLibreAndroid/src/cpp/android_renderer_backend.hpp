#pragma once

#include <mln/gfx/backend.hpp>
#include <mln/gfx/renderer_backend.hpp>
#include <mln/gfx/renderable.hpp>
#include <mln/util/image.hpp>

#include <android/native_window.h>

#include <functional>
#include <string>

namespace mln {
namespace android {

class AndroidRendererBackend {
public:
    AndroidRendererBackend() = default;
    AndroidRendererBackend(const AndroidRendererBackend&) = delete;
    AndroidRendererBackend& operator=(const AndroidRendererBackend&) = delete;
    virtual ~AndroidRendererBackend() = default;

    static std::unique_ptr<AndroidRendererBackend> Create(ANativeWindow* window, uint32_t msaaSamples = 1) {
        return mln::gfx::Backend::Create<AndroidRendererBackend, ANativeWindow*, uint32_t>(window, msaaSamples);
    }
    virtual mln::gfx::RendererBackend& getImpl() = 0;

    // The folder for compiled shaders, for backends that can keep them.
    virtual void setShaderCachePath(const std::string&) {}

    virtual void updateViewPort();

    // Ensures the current context is not cleaned up when destroyed
    virtual void markContextLost();

    virtual bool createSurface(ANativeWindow*) { return false; }
    virtual void destroySurface() {}

    // False while the platform surface is gone: the driver reported it lost
    // (VK_ERROR_SURFACE_LOST_KHR) and Android has not handed over a new one
    // through createSurface() yet. Frames are skipped in that window instead
    // of being attempted against a dead surface.
    virtual bool hasUsableSurface() const { return true; }

    // Runs one frame. Returns false when the frame was abandoned because the
    // platform surface went away while it was being rendered; the backend has
    // then released the surface and hasUsableSurface() is false until the next
    // createSurface().
    virtual bool renderFrame(const std::function<void()>& frame) {
        frame();
        return true;
    }

    virtual void resizeFramebuffer(int width, int height);
    virtual void enableFramebufferRead(bool value) {}
    virtual PremultipliedImage readFramebuffer();

    gfx::Renderable::SwapBehaviour getSwapBehavior() const { return swapBehaviour; }
    virtual void setSwapBehavior(gfx::Renderable::SwapBehaviour swapBehaviour);

protected:
    gfx::Renderable::SwapBehaviour swapBehaviour = gfx::Renderable::SwapBehaviour::NoFlush;
};

} // namespace android
} // namespace mln
