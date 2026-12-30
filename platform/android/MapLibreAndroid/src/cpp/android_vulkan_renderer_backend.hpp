#pragma once

#include <mln/vulkan/renderable_resource.hpp>
#include <mln/vulkan/renderer_backend.hpp>
#include "android_renderer_backend.hpp"
#include <android/native_window.h>

namespace mln {
namespace android {

class AndroidVulkanRendererBackend : public AndroidRendererBackend,
                                     public vulkan::RendererBackend,
                                     public vulkan::Renderable {
public:
    AndroidVulkanRendererBackend(ANativeWindow*, uint32_t msaaSamples = 1);
    ~AndroidVulkanRendererBackend() override;

    ANativeWindow* getWindow() { return window; }
    bool createSurface(ANativeWindow* window) override;
    void destroySurface() override;
    bool hasUsableSurface() const override { return !surfaceLost; }
    bool renderFrame(const std::function<void()>& frame) override;

    mln::gfx::RendererBackend& getImpl() override { return *this; }
    void setShaderCachePath(const std::string& folder) override { vulkan::RendererBackend::setShaderCachePath(folder); }

    void resizeFramebuffer(int width, int height) override;
    void enableFramebufferRead(bool value) override;
    PremultipliedImage readFramebuffer() override;

    // mln::gfx::RendererBackend implementation
public:
    mln::gfx::Renderable& getDefaultRenderable() override { return *this; }

protected:
    void activate() override {
        // no-op
    }
    void deactivate() override {
        // no-op
    }

    std::vector<const char*> getInstanceExtensions() override;

protected:
    // Wraps the swapchain creation so a surface Android has already torn
    // down (VK_ERROR_SURFACE_LOST_KHR, or no usable surface format) leaves
    // the backend alive and waiting for the next surface instead of
    // unwinding into a Java error.
    void initSwapchain() override;

    // Releases the dead surface and its swapchain and marks the backend as
    // having no usable surface. Rendering resumes with the next createSurface().
    void onSurfaceLost(const char* stage, const char* what);

    ANativeWindow* window;
    bool surfaceLost = false;

    MBGL_STORE_THREAD(tid);
};

} // namespace android
} // namespace mln
