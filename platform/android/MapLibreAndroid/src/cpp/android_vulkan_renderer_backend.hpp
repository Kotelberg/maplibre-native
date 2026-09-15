#pragma once

#include <mbgl/vulkan/renderable_resource.hpp>
#include <mbgl/vulkan/renderer_backend.hpp>
#include "android_renderer_backend.hpp"
#include <android/native_window.h>

namespace mbgl {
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

    mbgl::gfx::RendererBackend& getImpl() override { return *this; }

    std::vector<const char*> getInstanceExtensions() override;

    void resizeFramebuffer(int width, int height) override;
    void enableFramebufferRead(bool value) override;
    PremultipliedImage readFramebuffer() override;

    // mbgl::gfx::RendererBackend implementation
public:
    mbgl::gfx::Renderable& getDefaultRenderable() override { return *this; }

protected:
    void activate() override {
        // no-op
    }
    void deactivate() override {
        // no-op
    }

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
} // namespace mbgl
