#include "android_vulkan_renderer_backend.hpp"

#include <mbgl/gfx/backend_scope.hpp>
#include <mbgl/util/logging.hpp>
#include <mbgl/vulkan/context.hpp>
#include <mbgl/vulkan/renderable_resource.hpp>

#include <cassert>
#include <vulkan/vulkan_android.h>

namespace mbgl {
namespace android {

class AndroidVulkanRenderableResource final : public mbgl::vulkan::SurfaceRenderableResource {
public:
    AndroidVulkanRenderableResource(AndroidVulkanRendererBackend& backend_)
        : SurfaceRenderableResource(backend_) {}

    std::vector<const char*> getDeviceExtensions() override {
        return {
            VK_KHR_SWAPCHAIN_EXTENSION_NAME,
        };
    }

    void createPlatformSurface() override {
        auto& backendImpl = static_cast<AndroidVulkanRendererBackend&>(backend);
        const vk::AndroidSurfaceCreateInfoKHR createInfo({}, backendImpl.getWindow());
        surface = backendImpl.getInstance()->createAndroidSurfaceKHRUnique(
            createInfo, nullptr, backendImpl.getDispatcher());

        const int apiLevel = android_get_device_api_level();
        if (apiLevel < __ANDROID_API_Q__) {
            setSurfaceTransformPollingInterval(30);
        }
    }

    void bind() override {}
    void swap() override {
        vulkan::SurfaceRenderableResource::swap();

        const auto& swapBehaviour = static_cast<AndroidVulkanRendererBackend&>(backend).getSwapBehavior();
        if (swapBehaviour == gfx::Renderable::SwapBehaviour::Flush) {
            static_cast<vulkan::Context&>(backend.getContext()).waitFrame();
        }
    }

private:
};

AndroidVulkanRendererBackend::AndroidVulkanRendererBackend(ANativeWindow* window_, uint32_t msaaSamples)
    : vulkan::RendererBackend(gfx::ContextMode::Unique, msaaSamples),
      vulkan::Renderable({64, 64}, std::make_unique<AndroidVulkanRenderableResource>(*this)),
      window(window_) {
    init();
}

AndroidVulkanRendererBackend::~AndroidVulkanRendererBackend() = default;

bool AndroidVulkanRendererBackend::createSurface(ANativeWindow* window_) {
    window = window_;
    surfaceLost = false;
    setResource(std::make_unique<AndroidVulkanRenderableResource>(*this));

    initSurface();
    // May flag the surface as lost instead of throwing; the backend then
    // waits for Android to deliver the next surface.
    initSwapchain();

    return true;
}

void AndroidVulkanRendererBackend::destroySurface() {
    window = nullptr;
    setResource(nullptr);
}

void AndroidVulkanRendererBackend::initSwapchain() {
    try {
        vulkan::RendererBackend::initSwapchain();
    } catch (const std::exception& error) {
        // Android can retire a SurfaceView surface between surfaceCreated and
        // the render thread reaching this point (a screen pushed on top, the
        // view hidden, the window destroyed). The driver then reports
        // VK_ERROR_SURFACE_LOST_KHR, or on some drivers an empty format list
        // ("No suitable swapchain format found"). Either way no swapchain can
        // exist for this surface; a new one arrives through the normal
        // surfaceDestroyed / surfaceCreated pair, and any other swapchain
        // failure is retried the same way rather than killing the process.
        onSurfaceLost("swapchain creation", error.what());
    }
}

bool AndroidVulkanRendererBackend::renderFrame(const std::function<void()>& frame) {
    try {
        frame();
        return true;
    } catch (const vk::SurfaceLostKHRError& error) {
        // Raised by acquireNextImageKHR or presentKHR when the surface died
        // mid-frame. Every later frame would fail the same way until a new
        // surface exists, so release this one now and skip rendering until then.
        onSurfaceLost("frame", error.what());
        return false;
    }
}

void AndroidVulkanRendererBackend::onSurfaceLost(const char* stage, const char* what) {
    Log::Warning(Event::Render,
                 std::string("Vulkan surface lost during ") + stage + ", waiting for a new surface: " + what);

    if (device) {
        try {
            device->waitIdle(getDispatcher());
        } catch (const vk::SystemError& error) {
            Log::Warning(Event::Render, std::string("waitIdle after surface loss failed: ") + error.what());
        }
    }

    setResource(nullptr);
    window = nullptr;
    surfaceLost = true;
}

std::vector<const char*> AndroidVulkanRendererBackend::getInstanceExtensions() {
    auto extensions = mbgl::vulkan::RendererBackend::getInstanceExtensions();
    extensions.push_back(VK_KHR_SURFACE_EXTENSION_NAME);
    extensions.push_back(VK_KHR_ANDROID_SURFACE_EXTENSION_NAME);
    return extensions;
}

void AndroidVulkanRendererBackend::resizeFramebuffer(int, int) {
    if (context) {
        static_cast<vulkan::Context&>(*context).requestSurfaceUpdate();
    }
}

void AndroidVulkanRendererBackend::enableFramebufferRead(bool) {
    MBGL_VERIFY_THREAD(tid);

    if (!hasResource()) {
        return;
    }

    getResource<AndroidVulkanRenderableResource>().queueSurfaceRead();
}

PremultipliedImage AndroidVulkanRendererBackend::readFramebuffer() {
    MBGL_VERIFY_THREAD(tid);

    if (!hasResource()) {
        return PremultipliedImage();
    }

    return std::move(*getResource<AndroidVulkanRenderableResource>().readImage());
}

} // namespace android
} // namespace mbgl

namespace mbgl {
namespace gfx {

template <>
std::unique_ptr<android::AndroidRendererBackend> Backend::Create<mbgl::gfx::Backend::Type::Vulkan>(
    ANativeWindow* window, uint32_t msaaSamples) {
    return std::make_unique<android::AndroidVulkanRendererBackend>(window, msaaSamples);
}

} // namespace gfx
} // namespace mbgl
