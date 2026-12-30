#include <mln/vulkan/shader_compiler.hpp>

#include <glslang/Public/ShaderLang.h>
#include <glslang/Public/ResourceLimits.h>
#include <SPIRV/GlslangToSpv.h>

namespace mln {
namespace vulkan {

namespace {

constexpr auto targetClientVersion = glslang::EShTargetVulkan_1_0;
constexpr auto targetLanguageVersion = glslang::EShTargetSpv_1_0;
constexpr auto defaultVersion = 450;
constexpr auto messages = static_cast<EShMessages>(EShMsgSpvRules | EShMsgVulkanRules);

} // namespace

std::vector<uint32_t> compileShader(const ShaderStage stage,
                                    const std::string& preamble,
                                    const std::string& source,
                                    std::string& error) {
    const auto language = stage == ShaderStage::Vertex ? EShLangVertex : EShLangFragment;
    glslang::TShader glslShader(language);

    const std::string shaderStr = "#version " + std::to_string(defaultVersion) + "\n" + source;
    const char* shaderData = shaderStr.data();
    const int shaderDataSize = static_cast<int>(shaderStr.size());

    glslShader.setPreamble(preamble.c_str());
    glslShader.setStringsWithLengths(&shaderData, &shaderDataSize, 1);
    glslShader.setEnvClient(glslang::EShClientVulkan, targetClientVersion);
    glslShader.setEnvTarget(glslang::EShTargetSpv, targetLanguageVersion);
    glslShader.setEntryPoint("main");

    if (!glslShader.parse(GetDefaultResources(), defaultVersion, ENoProfile, false, true, messages)) {
        error = glslShader.getInfoLog();
        return {};
    }

    glslang::TProgram glslProgram;
    glslProgram.addShader(&glslShader);

    if (!glslProgram.link(messages)) {
        error = glslProgram.getInfoLog();
        return {};
    }

    glslang::SpvOptions options;

    options.disableOptimizer = false;
    options.optimizeSize = true;

#ifndef NDEBUG
    options.generateDebugInfo = true;
    options.validate = true;
#else
    options.stripDebugInfo = true;
#endif

    std::vector<uint32_t> spirv;
    glslang::GlslangToSpv(*glslProgram.getIntermediate(language), spirv, &options);

    return spirv;
}

} // namespace vulkan
} // namespace mln
