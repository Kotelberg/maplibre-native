#if MLN_RENDER_BACKEND_VULKAN
#include <mln/test/util.hpp>

#include <mln/gfx/backend_scope.hpp>
#include <mln/gfx/command_encoder.hpp>
#include <mln/gfx/offscreen_texture.hpp>
#include <mln/gfx/render_pass.hpp>
#include <mln/renderer/shadows/shadow_map.hpp>
#include <mln/test/fixture_log_observer.hpp>
#include <mln/util/color.hpp>
#include <mln/vulkan/context.hpp>
#include <mln/vulkan/headless_backend.hpp>
#include <mln/vulkan/renderable_resource.hpp>
#include <mln/vulkan/texture2d.hpp>

using namespace mln;

// A map that starts flat samples the far shadow cascade long before that cascade renders: its
// texture is created up front, and drawing the buildings creates its sampler. When the map tilted,
// the first render pass on it began without a framebuffer and crashed the driver.
TEST(VulkanOffscreenTexture, RendersAfterBeingCreatedAndSampled) {
    constexpr Size size{32, 32};
    vulkan::HeadlessBackend backend(size);
    gfx::BackendScope scope{backend};
    auto& context = backend.getContext<vulkan::Context>();

    for (const bool depth : {true, false}) {
        SCOPED_TRACE(depth ? "with depth" : "color only");
        context.beginFrame();
        auto target = context.createOffscreenTexture(size, gfx::TextureChannelDataType::UnsignedByte, depth, false);
        auto& texture = static_cast<vulkan::Texture2D&>(*target->getTexture());

        texture.create();
        ASSERT_TRUE(texture.getVulkanSampler());

        auto& resource = target->getResource<vulkan::RenderableResource>();
        resource.bind();
        ASSERT_TRUE(resource.getFramebuffer());

        auto encoder = context.createCommandEncoder();
        encoder->createRenderPass("offscreen texture", {*target, Color{1.0f, 0.0f, 0.0f, 1.0f}, 1.0f, {}}).reset();
        encoder.reset();
        context.submitFrame();

        backend.getDevice()->waitIdle(backend.getDispatcher());
    }
}

// The shadow map was filled with an upload, which an attachment texture does not allow: it has no
// transfer usage, and its layout is undefined. The validation layer reports that where it is installed.
TEST(VulkanOffscreenTexture, ShadowMapIsFilledWithoutUpload) {
    vulkan::HeadlessBackend backend({32, 32});
    gfx::BackendScope scope{backend};
    auto& context = backend.getContext<vulkan::Context>();
    context.beginFrame();
    const auto uploads = context.renderingStats().numTextureUpdates;

    FixtureLog log;
    ShadowMap shadowMap(32);
    shadowMap.ensure(context, "shadow");
    context.submitFrame();
    backend.getDevice()->waitIdle(backend.getDispatcher());

    EXPECT_EQ(uploads, context.renderingStats().numTextureUpdates);
    for (const auto& message : log.unchecked()) {
        EXPECT_NE(EventSeverity::Error, message.severity) << message.msg;
    }
}

#endif
