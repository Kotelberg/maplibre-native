#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace mln {
namespace vulkan {

enum class ShaderStage : uint8_t {
    Vertex,
    Fragment
};

/// Translates GLSL to SPIR-V. Needs a live `Context`, which sets up the compiler.
/// @param preamble Text in front of the source, such as defines
/// @param error Set to the compiler's messages when the result is empty
std::vector<uint32_t> compileShader(ShaderStage stage,
                                    const std::string& preamble,
                                    const std::string& source,
                                    std::string& error);

/// Changes whenever `compileShader` can give another result for the same text.
std::string shaderCompilerVersion();

} // namespace vulkan
} // namespace mln
