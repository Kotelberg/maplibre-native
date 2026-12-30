#if MLN_RENDER_BACKEND_VULKAN
#include <mln/test/util.hpp>

#include <mln/gfx/backend_scope.hpp>
#include <mln/vulkan/context.hpp>
#include <mln/vulkan/headless_backend.hpp>
#include <mln/vulkan/shader_compiler.hpp>

#include <algorithm>

using namespace mln;

namespace {

constexpr uint32_t opString = 7;
constexpr uint32_t opLine = 8;

bool hasInstruction(const std::vector<uint32_t>& spirv, uint32_t opcode) {
    constexpr std::size_t headerWords = 5;
    for (std::size_t i = headerWords; i < spirv.size(); i += std::max(1u, spirv[i] >> 16)) {
        if ((spirv[i] & 0xffff) == opcode) return true;
    }
    return false;
}

} // namespace

// Debug information holds the whole source text and a line number for each step, which costs time in the compiler
// and in the driver. Only debug builds may have it.
TEST(VulkanShaderCompiler, DebugInfoOnlyInDebugBuilds) {
    vulkan::HeadlessBackend backend({32, 32});
    gfx::BackendScope scope{backend};
    (void)backend.getContext<vulkan::Context>();

    std::string error;
    const auto spirv = vulkan::compileShader(vulkan::ShaderStage::Fragment,
                                             "#define COLOR vec4(1.0)\n",
                                             "layout(location = 0) out vec4 color;\nvoid main() { color = COLOR; }\n",
                                             error);
    ASSERT_FALSE(spirv.empty()) << error;
#ifdef NDEBUG
    constexpr bool debug = false;
#else
    constexpr bool debug = true;
#endif
    EXPECT_EQ(debug, hasInstruction(spirv, opString));
    EXPECT_EQ(debug, hasInstruction(spirv, opLine));
}

#endif
