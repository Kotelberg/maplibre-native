#include <mln/shaders/mtl/shadow_depth.hpp>
#include <mln/shaders/shader_defines.hpp>

namespace mln {
namespace shaders {

using ShadowDepthShaderSource = ShaderSource<BuiltIn::ShadowDepthShader, gfx::Backend::Type::Metal>;

// Reuses the fill-extrusion vertex-attribute ids so the FE bucket binders feed this caster.
const std::array<AttributeInfo, 3> ShadowDepthShaderSource::attributes = {
    AttributeInfo{0, gfx::AttributeDataType::Short2, shadowDepthUBOCount + 0, idFillExtrusionPosVertexAttribute},
    AttributeInfo{1, gfx::AttributeDataType::UShort2, shadowDepthUBOCount + 0, idFillExtrusionDecimalsEdAttribute},
    AttributeInfo{2, gfx::AttributeDataType::Float2, shadowDepthUBOCount + 1, idFillExtrusionHeightVertexAttribute},
};

// Instanced WALL caster: static unit-quad pos (per-vertex), per-edge OutlineInstance
// (pos + decimals_ed), and data-driven base/height (per-instance). OutlinePos/DecimalsEd
// are read in-shader via the raw `outline` buffer (buffer shadowDepthUBOCount+1), so
// they appear as instance attributes only to bind that buffer — they are NOT declared
// in the shader's VertexStage (attribute slots 1/2 are unused there).
using ShadowDepthInstancedShaderSource = ShaderSource<BuiltIn::ShadowDepthInstancedShader, gfx::Backend::Type::Metal>;

const std::array<AttributeInfo, 1> ShadowDepthInstancedShaderSource::attributes = {
    AttributeInfo{0, gfx::AttributeDataType::Short2, shadowDepthUBOCount + 0, idFillExtrusionPosVertexAttribute},
};
// Color, base and height share one interleaved buffer. Each gets its own buffer index, so a layout
// with a constant color (no buffer) never overrides the stride and step rate of base and height.
const std::array<AttributeInfo, 5> ShadowDepthInstancedShaderSource::instanceAttributes = {
    AttributeInfo{1, gfx::AttributeDataType::Short2, shadowDepthUBOCount + 1, idFillExtrusionOutlinePosAttribute},
    AttributeInfo{2, gfx::AttributeDataType::UShort2, shadowDepthUBOCount + 1, idFillExtrusionDecimalsEdAttribute},

    // Data driven
    AttributeInfo{3, gfx::AttributeDataType::Float4, shadowDepthUBOCount + 2, idFillExtrusionColorVertexAttribute},
    AttributeInfo{4, gfx::AttributeDataType::Float2, shadowDepthUBOCount + 3, idFillExtrusionBaseVertexAttribute},
    AttributeInfo{5, gfx::AttributeDataType::Float2, shadowDepthUBOCount + 4, idFillExtrusionHeightVertexAttribute},
};

} // namespace shaders
} // namespace mln
