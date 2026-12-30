#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace mln {
namespace vulkan {

enum class ShaderStage : uint8_t {
    Vertex,
    Fragment
};

/// The state of the compiler that all maps of the process share. The last owner frees it.
class ShaderCompiler : public std::enable_shared_from_this<ShaderCompiler> {
public:
    static std::shared_ptr<ShaderCompiler> get();
    ~ShaderCompiler();

    /// Builds the tables of built-in functions on a thread of its own. Otherwise the first shader does that, and it
    /// takes much longer than the shader itself. Closing a map never waits for the thread. Only a shader that is
    /// compiled meanwhile does, which needs the tables anyway, and the end of the process.
    void prepare();

private:
    ShaderCompiler();

    std::atomic<bool> prepared = false;
};

/// Translates GLSL to SPIR-V. Needs a live `ShaderCompiler`, such as that of a `Context`.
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
