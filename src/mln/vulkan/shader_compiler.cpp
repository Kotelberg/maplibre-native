#include <mln/vulkan/shader_compiler.hpp>

#include <mln/util/chrono.hpp>
#include <mln/util/logging.hpp>
#include <mln/util/platform.hpp>

#include <glslang/Public/ShaderLang.h>
#include <glslang/Public/ResourceLimits.h>
#include <SPIRV/GlslangToSpv.h>

#include <chrono>
#include <condition_variable>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <thread>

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

// The end of the process destroys global objects that glslang still uses on the thread of `prepare()`. So it waits for
// a thread that has begun its work, and one that has not begins none.
class ProcessEnd {
public:
    static ProcessEnd& get() {
        // Never destroyed, because a thread can still leave `finished()` while the process ends
        static auto& instance = *new ProcessEnd();
        static const Waiter waiter{instance};
        return instance;
    }

    void started() {
        std::scoped_lock lock(mutex);
        ++threads;
    }

    void finished() {
        std::scoped_lock lock(mutex);
        --threads;
        changed.notify_all();
    }

    bool hasCome() const {
        std::scoped_lock lock(mutex);
        return ended;
    }

private:
    struct Waiter {
        ProcessEnd& end;
        ~Waiter() {
            std::unique_lock lock(end.mutex);
            end.ended = true;
            end.changed.wait(lock, [&] { return end.threads == 0; });
        }
    };

    mutable std::mutex mutex;
    std::condition_variable changed;
    int threads = 0;
    bool ended = false;
};

} // namespace

std::shared_ptr<ShaderCompiler> ShaderCompiler::get() {
    static std::mutex mutex;
    static std::weak_ptr<ShaderCompiler> weak;

    std::scoped_lock lock(mutex);
    auto compiler = weak.lock();
    if (!compiler) {
        compiler.reset(new ShaderCompiler());
        weak = compiler;
    }
    return compiler;
}

ShaderCompiler::ShaderCompiler() {
    glslang::InitializeProcess();
}

ShaderCompiler::~ShaderCompiler() {
    glslang::FinalizeProcess();
}

void ShaderCompiler::prepare() {
    if (prepared.exchange(true)) return;

    // Not in the background pool, because closing the last map waits for that. The thread is an owner itself, so the
    // maps can be closed while it works.
    const auto build = [weak = weak_from_this()] {
        const auto compiler = weak.lock();
        if (!compiler || ProcessEnd::get().hasCome()) return;

        const auto start = Clock::now();
        std::string error;
        compileShader(ShaderStage::Vertex, "", "void main() { gl_Position = vec4(0.0); }\n", error);

        std::ostringstream message;
        message << "Vulkan shader compiler prepared on its own thread in " << std::fixed << std::setprecision(1)
                << std::chrono::duration<double, std::milli>(Clock::now() - start).count() << " ms";
        Log::Info(Event::Shader, message.str());
    };
    auto& processEnd = ProcessEnd::get();
    processEnd.started();
    try {
        std::thread([build, &processEnd] {
            platform::setCurrentThreadName("ShaderCompiler");
            build();
            processEnd.finished();
        }).detach();
    } catch (...) {
        // Without a thread the first shader builds the tables
        processEnd.finished();
    }
}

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
