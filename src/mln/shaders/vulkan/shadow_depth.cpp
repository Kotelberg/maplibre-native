#include <mln/shaders/vulkan/shadow_depth.hpp>
#include <mln/shaders/shader_defines.hpp>

namespace mln {
namespace shaders {

// Reuses the fill-extrusion vertex-attribute ids so the FE bucket binders feed this caster.
using ShadowDepthShaderSource = ShaderSource<BuiltIn::ShadowDepthShader, gfx::Backend::Type::Vulkan>;

const std::array<AttributeInfo, 3> ShadowDepthShaderSource::attributes = {
    AttributeInfo{0, gfx::AttributeDataType::Short2, idFillExtrusionPosVertexAttribute},
    AttributeInfo{1, gfx::AttributeDataType::UShort2, idFillExtrusionDecimalsEdAttribute},
    AttributeInfo{2, gfx::AttributeDataType::Float2, idFillExtrusionHeightVertexAttribute},
};

const std::array<TextureInfo, 0> ShadowDepthShaderSource::textures = {};

// Instanced WALL caster: mirrors the visible FillExtrusionInstancedShader binding layout — static unit
// quad pos (per-vertex), per-edge OutlineInstance pos+decimals_ed routed into the SSBO via the
// idFillExtrusionInstancedDrawableUBO tag, and data-driven color/base/height (per-instance). color is kept in the
// metadata to anchor the interleaved instance paint buffer even though the caster doesn't shade.
using ShadowDepthInstancedShaderSource = ShaderSource<BuiltIn::ShadowDepthInstancedShader, gfx::Backend::Type::Vulkan>;

const std::array<AttributeInfo, 1> ShadowDepthInstancedShaderSource::attributes = {
    AttributeInfo{0, gfx::AttributeDataType::Short2, idFillExtrusionPosVertexAttribute},
};
const std::array<AttributeInfo, 5> ShadowDepthInstancedShaderSource::instanceAttributes = {
    AttributeInfo{
        1, gfx::AttributeDataType::Short2, idFillExtrusionOutlinePosAttribute, idFillExtrusionInstancedDrawableUBO},
    AttributeInfo{
        2, gfx::AttributeDataType::UShort2, idFillExtrusionDecimalsEdAttribute, idFillExtrusionInstancedDrawableUBO},

    // Data driven
    AttributeInfo{3, gfx::AttributeDataType::Float4, idFillExtrusionColorVertexAttribute},
    AttributeInfo{4, gfx::AttributeDataType::Float2, idFillExtrusionBaseVertexAttribute},
    AttributeInfo{5, gfx::AttributeDataType::Float2, idFillExtrusionHeightVertexAttribute},
};

} // namespace shaders
} // namespace mln
