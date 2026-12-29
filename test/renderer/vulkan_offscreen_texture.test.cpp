#if MLN_RENDER_BACKEND_VULKAN
#include <mln/test/util.hpp>

#include <mln/gfx/backend_scope.hpp>
#include <mln/gfx/command_encoder.hpp>
#include <mln/gfx/offscreen_texture.hpp>
#include <mln/gfx/render_pass.hpp>
#include <mln/util/color.hpp>
#include <mln/vulkan/context.hpp>
#include <mln/vulkan/headless_backend.hpp>
#include <mln/vulkan/renderable_resource.hpp>
#include <mln/vulkan/texture2d.hpp>

#include <vector>

using namespace mln;

// A map that starts flat samples the far shadow cascade long before that cascade renders: its
// texture is filled when it is allocated, and drawing the buildings creates its sampler. When the
// map tilted, the first render pass on it began without a framebuffer and crashed the driver.
TEST(VulkanOffscreenTexture, RendersAfterBeingFilledAndSampled) {
    constexpr Size size{32, 32};
    vulkan::HeadlessBackend backend(size);
    gfx::BackendScope scope{backend};
    auto& context = backend.getContext<vulkan::Context>();

    for (const bool depth : {true, false}) {
        SCOPED_TRACE(depth ? "with depth" : "color only");
        context.beginFrame();
        auto target = context.createOffscreenTexture(size, gfx::TextureChannelDataType::UnsignedByte, depth, false);
        auto& texture = static_cast<vulkan::Texture2D&>(*target->getTexture());

        const std::vector<uint8_t> white(texture.getDataSize(), 0xFF);
        texture.create();
        texture.upload(white.data(), size);
        ASSERT_TRUE(texture.getVulkanSampler());

        auto& resource = target->getResource<vulkan::RenderableResource>();
        resource.bind();
        ASSERT_TRUE(resource.getFramebuffer());

        auto encoder = context.createCommandEncoder();
        encoder->createRenderPass("offscreen texture", {*target, Color{1.0f, 0.0f, 0.0f, 1.0f}, 1.0f, {}}).reset();
        encoder.reset();
        context.submitFrame();

        const auto image = target->readStillImage();
        ASSERT_EQ(size, image.size);
        EXPECT_EQ(255, image.data[0]);
        EXPECT_EQ(0, image.data[1]);
        EXPECT_EQ(0, image.data[2]);
        EXPECT_EQ(255, image.data[3]);
    }
}

#endif
