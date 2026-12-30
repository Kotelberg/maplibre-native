#include <mln/shaders/vulkan/shader_program.hpp>

#include <mln/gfx/render_pass.hpp>
#include <mln/vulkan/context.hpp>
#include <mln/vulkan/renderer_backend.hpp>
#include <mln/vulkan/renderable_resource.hpp>
#include <mln/vulkan/shader_compiler.hpp>
#include <mln/vulkan/uniform_buffer.hpp>
#include <mln/vulkan/vertex_attribute.hpp>
#include <mln/shaders/program_parameters.hpp>
#include <mln/shaders/shader_manifest.hpp>
#include <mln/shaders/vulkan/common.hpp>
#include <mln/util/logging.hpp>

#include <cstring>
#include <utility>
#include <algorithm>

using namespace std::string_literals;

namespace mln {

namespace vulkan {

ShaderProgram::ShaderProgram(shaders::BuiltIn shaderID,
                             const std::string& name,
                             const std::string_view& vertex,
                             const std::string_view& fragment,
                             const ProgramParameters& programParameters,
                             const mln::unordered_map<std::string, std::string>& additionalDefines,
                             bool skipsClipSpaceYFlip_,
                             RendererBackend& backend_,
                             gfx::ContextObserver& observer)
    : ShaderProgramBase(),
      shaderName(name),
      skipsClipSpaceYFlip(skipsClipSpaceYFlip_),
      backend(backend_),
      context(static_cast<Context&>(backend.getContext())) {
    pipelines = std::make_shared<std::unordered_map<std::size_t, vk::UniquePipeline>>();

    std::string defineStr = programParameters.getDefinesString() + "\n\n";
    for (const auto& define : additionalDefines) {
        defineStr += "#define " + define.first + " " + define.second + "\n";
    }

    const auto& renderableResource = backend.getDefaultRenderable().getResource<SurfaceRenderableResource>();
    if (renderableResource.hasSurfaceTransformSupport()) {
        defineStr += "#define USE_SURFACE_TRANSFORM";
    }

    observer.onPreCompileShader(shaderID, gfx::Backend::Type::Vulkan, defineStr);

    const auto compile = [&](const ShaderStage stage, const std::string_view& data, const char* prelude) {
        std::string error;
        auto spirv = compileShader(stage, defineStr + "\n" + prelude, std::string(data), error);
        if (spirv.empty()) {
            mln::Log::Error(mln::Event::Shader, shaderName + " - " + error);
            observer.onShaderCompileFailed(shaderID, gfx::Backend::Type::Vulkan, defineStr);
        }
        return spirv;
    };

    const auto vertexSpirv = compile(
        ShaderStage::Vertex,
        vertex,
        shaders::ShaderSource<shaders::BuiltIn::Prelude, gfx::Backend::Type::Vulkan>::vertex);
    const auto fragmentSpirv = compile(
        ShaderStage::Fragment,
        fragment,
        shaders::ShaderSource<shaders::BuiltIn::Prelude, gfx::Backend::Type::Vulkan>::fragment);

    if (vertexSpirv.empty() || fragmentSpirv.empty()) return;

    const auto& device = backend.getDevice();
    const auto& dispatcher = backend.getDispatcher();

    vertexShader = device->createShaderModuleUnique(
        vk::ShaderModuleCreateInfo(vk::ShaderModuleCreateFlags(), vertexSpirv), nullptr, dispatcher);
    fragmentShader = device->createShaderModuleUnique(
        vk::ShaderModuleCreateInfo(vk::ShaderModuleCreateFlags(), fragmentSpirv), nullptr, dispatcher);

    backend.setDebugName(vertexShader.get(), shaderName + ".vert");
    backend.setDebugName(fragmentShader.get(), shaderName + ".frag");

    observer.onPostCompileShader(shaderID, gfx::Backend::Type::Vulkan, defineStr);
}

ShaderProgram::~ShaderProgram() noexcept {
    if (pipelines->empty()) {
        return;
    }

    context.enqueueDeletion([ptr = std::move(pipelines)](auto&) mutable { ptr.reset(); });
}

const vk::UniquePipeline& ShaderProgram::getPipeline(const PipelineInfo& pipelineInfo) {
    auto& pipeline = pipelines->operator[](pipelineInfo.hash());
    if (pipeline) return pipeline;

    const auto vertexInputState = vk::PipelineVertexInputStateCreateInfo()
                                      .setVertexBindingDescriptions(pipelineInfo.inputBindings)
                                      .setVertexAttributeDescriptions(pipelineInfo.inputAttributes);

    const auto inputAssemblyState = vk::PipelineInputAssemblyStateCreateInfo().setTopology(pipelineInfo.topology);

    const auto viewportState = vk::PipelineViewportStateCreateInfo().setViewportCount(1).setScissorCount(1);

    // Vulkan evaluates winding in y-down framebuffer space; the fixed CullFaceWindingType ->
    // vk::FrontFace mapping (PipelineInfo::vulkanFrontFace) assumes the vertex stage's clip-space
    // y-flip. A program that skips the flip (raw clip space, e.g. the light-space shadow casters)
    // has mirrored apparent winding, so flip the front face to keep gfx::CullFaceMode semantics.
    const auto frontFace = !skipsClipSpaceYFlip
                               ? pipelineInfo.frontFace
                               : (pipelineInfo.frontFace == vk::FrontFace::eClockwise ? vk::FrontFace::eCounterClockwise
                                                                                      : vk::FrontFace::eClockwise);

    const auto rasterState = vk::PipelineRasterizationStateCreateInfo()
                                 .setCullMode(pipelineInfo.cullMode)
                                 .setFrontFace(frontFace)
                                 .setPolygonMode(pipelineInfo.polygonMode)
                                 .setLineWidth(1.0f);

    // Must match the target render pass's sample count (e1 for offscreen; the surface's MSAA count when enabled).
    const auto multisampleState = vk::PipelineMultisampleStateCreateInfo().setRasterizationSamples(
        pipelineInfo.rasterizationSamples);

    const auto stencilState = vk::StencilOpState()
                                  .setCompareOp(pipelineInfo.stencilFunction)
                                  .setPassOp(pipelineInfo.stencilPass)
                                  .setFailOp(pipelineInfo.stencilFail)
                                  .setDepthFailOp(pipelineInfo.stencilDepthFail);

    const auto depthStencilState = vk::PipelineDepthStencilStateCreateInfo()
                                       .setDepthTestEnable(pipelineInfo.depthTest)
                                       .setDepthWriteEnable(pipelineInfo.depthWrite)
                                       .setDepthBoundsTestEnable(false)
                                       .setMinDepthBounds(0.0f)
                                       .setMaxDepthBounds(1.0f)
                                       .setDepthCompareOp(pipelineInfo.depthFunction)
                                       .setStencilTestEnable(pipelineInfo.stencilTest)
                                       .setFront(stencilState)
                                       .setBack(stencilState);

    const auto colorBlendAttachments = vk::PipelineColorBlendAttachmentState()
                                           .setBlendEnable(pipelineInfo.colorBlend)
                                           .setColorBlendOp(pipelineInfo.colorBlendFunction)
                                           .setSrcColorBlendFactor(pipelineInfo.srcBlendFactor)
                                           .setDstColorBlendFactor(pipelineInfo.dstBlendFactor)
                                           .setAlphaBlendOp(pipelineInfo.colorBlendFunction)
                                           .setSrcAlphaBlendFactor(pipelineInfo.srcBlendFactor)
                                           .setDstAlphaBlendFactor(pipelineInfo.dstBlendFactor)
                                           .setColorWriteMask(pipelineInfo.colorMask);

    const auto colorBlendState = vk::PipelineColorBlendStateCreateInfo()
                                     .setAttachmentCount(1)
                                     .setPAttachments(&colorBlendAttachments)
                                     .setLogicOpEnable(VK_FALSE)
                                     .setLogicOp(vk::LogicOp::eCopy);

    // values available for core 1.0
    // vk::DynamicState::eViewport,
    // vk::DynamicState::eScissor,
    // vk::DynamicState::eLineWidth,
    // vk::DynamicState::eStencilCompareMask,
    // vk::DynamicState::eStencilWriteMask,
    // vk::DynamicState::eStencilReference,
    // vk::DynamicState::eBlendConstants,
    // vk::DynamicState::eDepthBias,
    // vk::DynamicState::eDepthBounds,

    const auto& dynamicValues = pipelineInfo.getDynamicStates(backend);
    const vk::PipelineDynamicStateCreateInfo dynamicState({}, dynamicValues);

    const auto& device = backend.getDevice();
    const auto& dispatcher = backend.getDispatcher();
    const auto& pipelineLayout = pipelineInfo.usePushConstants ? context.getPushConstantPipelineLayout()
                                                               : context.getGeneralPipelineLayout();

    const std::array<vk::PipelineShaderStageCreateInfo, 2> shaderStages = {
        vk::PipelineShaderStageCreateInfo()
            .setStage(vk::ShaderStageFlagBits::eVertex)
            .setModule(vertexShader.get())
            .setPName("main"),

        vk::PipelineShaderStageCreateInfo()
            .setStage(vk::ShaderStageFlagBits::eFragment)
            .setModule(fragmentShader.get())
            .setPName("main")};

    const auto pipelineCreateInfo = vk::GraphicsPipelineCreateInfo()
                                        .setStages(shaderStages)
                                        .setPVertexInputState(&vertexInputState)
                                        .setPInputAssemblyState(&inputAssemblyState)
                                        .setPViewportState(&viewportState)
                                        .setPRasterizationState(&rasterState)
                                        .setPMultisampleState(&multisampleState)
                                        .setPDepthStencilState(&depthStencilState)
                                        .setPColorBlendState(&colorBlendState)
                                        .setPDynamicState(&dynamicState)
                                        .setLayout(pipelineLayout.get())
                                        .setRenderPass(pipelineInfo.renderPass);

    pipeline = std::move(device->createGraphicsPipelineUnique(nullptr, pipelineCreateInfo, nullptr, dispatcher).value);
    backend.setDebugName(pipeline.get(), shaderName + "_pipeline");

    return pipeline;
}

bool ShaderProgram::hasTextures() const {
    return std::any_of(
        textureBindings.begin(), textureBindings.end(), [](const auto& texture) { return texture.has_value(); });
}

void ShaderProgram::initVertexAttribute(const shaders::AttributeInfo& info) {
    const auto index = static_cast<int>(info.index);
#if !defined(NDEBUG)
    // Indexes must be unique, if there's a conflict check the `attributes` array in the shader
    vertexAttributes.visitAttributes([&](const gfx::VertexAttribute& attrib) { assert(attrib.getIndex() != index); });
#endif
    vertexAttributes.set(info.id, index, info.dataType, 1);

    if (info.ubo != -1) {
        auto& attrib = static_cast<VertexAttribute&>(*vertexAttributes.get(info.id));
        attrib.setUBO(info.ubo);
    }
}

void ShaderProgram::initInstanceAttribute(const shaders::AttributeInfo& info) {
    // Index is the block index of the instance attribute
    const auto index = static_cast<int>(info.index);
#if !defined(NDEBUG)
    // Indexes must not be reused by regular attributes or uniform blocks
    // More than one instance attribute can have the same index, if they share the block
    instanceAttributes.visitAttributes([&](const gfx::VertexAttribute& attrib) { assert(attrib.getIndex() != index); });
#endif
    instanceAttributes.set(info.id, index, info.dataType, 1);

    if (info.ubo != -1) {
        auto& attrib = static_cast<VertexAttribute&>(*instanceAttributes.get(info.id));
        attrib.setUBO(info.ubo);
    }
}

void ShaderProgram::initTexture(const shaders::TextureInfo& info) {
    assert(info.id < textureBindings.size());
    if (info.id >= textureBindings.size()) {
        return;
    }
    textureBindings[info.id] = info.index;
}

} // namespace vulkan
} // namespace mln
