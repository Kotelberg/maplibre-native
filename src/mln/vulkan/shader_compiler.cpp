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
// Raise this after a change here that the compiler's own version and the values above do not show
constexpr auto revision = 1;

glslang::SpvOptions spvOptions() {
    glslang::SpvOptions options;

    options.disableOptimizer = false;
    options.optimizeSize = true;

#ifndef NDEBUG
    options.generateDebugInfo = true;
    options.validate = true;
#else
    options.stripDebugInfo = true;
#endif

    return options;
}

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

    auto options = spvOptions();
    std::vector<uint32_t> spirv;
    glslang::GlslangToSpv(*glslProgram.getIntermediate(language), spirv, &options);

    return spirv;
}

std::string shaderCompilerVersion() {
    const auto version = glslang::GetVersion();
    const auto options = spvOptions();
    std::string result = "glslang " + std::to_string(version.major) + "." + std::to_string(version.minor) + "." +
                         std::to_string(version.patch) + version.flavor;
    for (const int value : {glslang::GetSpirvGeneratorVersion(),
                            static_cast<int>(targetClientVersion),
                            static_cast<int>(targetLanguageVersion),
                            defaultVersion,
                            static_cast<int>(messages),
                            static_cast<int>(options.generateDebugInfo),
                            static_cast<int>(options.stripDebugInfo),
                            static_cast<int>(options.disableOptimizer),
                            static_cast<int>(options.optimizeSize),
                            revision}) {
        result += " " + std::to_string(value);
    }
    return result;
}

} // namespace vulkan
} // namespace mln
