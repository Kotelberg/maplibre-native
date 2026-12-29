#pragma once

#include <mln/shaders/shader_source.hpp>
#include <mln/shaders/vulkan/shader_program.hpp>
#include <mln/shaders/layer_ubo.hpp>

namespace mln {
namespace shaders {

// Caster pass: render every fill-extrusion building from the sun's point of view into an
// offscreen RGBA8 target, packing each fragment's [0,1] light-space depth. Mirrors the GLES/Metal
// ShadowDepthShader. Vulkan specifics vs GL:
//   * Vulkan NDC z is already [0,1] (like Metal), so — unlike GL — we do NOT remap gl_Position.z
//     ([-1,1]) ; the light_matrix bakes the [0,1] remap and clip.z/clip.w is the packed metric.
//   * The caster renders into the offscreen light-space target, so it must NOT call
//     applySurfaceTransform() (no Vulkan y-flip / no Android surface rotation). The receivers
//     compute their shadow-space uv from the SAME light_matrix without a uv.y flip, so the
//     rasterize/sample conventions cancel (the GLES convention) and the texel lookup aligns.
//     Skipping the y-flip also MIRRORS the apparent triangle winding in Vulkan's y-down
//     framebuffer space (every other Vulkan vertex stage ends with gl_Position.y *= -1.0, which
//     the fixed CullFaceWindingType -> vk::FrontFace mapping assumes). These shader sources
//     declare `skipsClipSpaceYFlip` so the backend flips vk::FrontFace for their pipelines,
//     keeping gfx::CullFaceMode meaning the same thing it means on every backend (without this
//     the roof caster's back-face culling culls the roofs instead and the shadow map loses its
//     nearest-to-light occluders).
//   * Reuses the fill-extrusion vertex-attribute ids (pos/decimals_ed/height) so the FE bucket
//     binders feed this caster.

// The roof caster (ShadowDepthShader) draws the bucket's footprint triangles. A roof is always the
// top of the building, so its z is the height. The wall caster (ShadowDepthInstancedShader, below)
// reads the same per-edge OutlineInstance SSBO the visible instanced FE uses.
constexpr auto shadowDepthShaderPrelude = R"(#define idShadowDepthDrawableUBO  drawableUBOStartId
#define idFillExtrusionInstancedDrawableUBO  drawableSSBOStartId)";

template <>
struct ShaderSource<BuiltIn::ShadowDepthShader, gfx::Backend::Type::Vulkan> {
    static constexpr const char* name = "ShadowDepthShader";

    static const std::array<AttributeInfo, 3> attributes; // pos, decimals_ed, height
    static constexpr std::array<AttributeInfo, 0> instanceAttributes{};
    static const std::array<TextureInfo, 0> textures;

    // Light-space pass: no applySurfaceTransform()/y-flip, so apparent winding is mirrored — the
    // backend must flip vk::FrontFace for this shader's pipelines (see header comment).
    static constexpr bool skipsClipSpaceYFlip = true;

    static constexpr auto prelude = shadowDepthShaderPrelude;
    static constexpr auto vertex = R"(

layout(location = 0) in ivec2 in_position;
layout(location = 1) in uvec2 in_decimals_ed;
#if !defined(HAS_UNIFORM_u_height)
layout(location = 2) in vec2 in_height;
#endif

layout(set = DRAWABLE_UBO_SET_INDEX, binding = idShadowDepthDrawableUBO) uniform ShadowDepthDrawableUBO {
    mat4 light_matrix;
    float base_t;
    float height_t;
    float u_base;
    float u_height;
} drawable;

// The [0,1] light-space depth metric the receiver compares against.
layout(location = 0) out float frag_depth01;

void main() {
    // Match the visible FE / receiver vertex EXACTLY so the caster co-locates with the building you
    // see: same per-vertex interpolation factor (NOT a hardcoded 0.0) in the data-driven branch.
#if defined(HAS_UNIFORM_u_height)
    float height = max(drawable.u_height, 0.0);
#else
    float height = max(unpack_mix_float(in_height, drawable.height_t), 0.0);
#endif

    const vec2 decimals = unpack_float(floor(in_decimals_ed.x / 2)) / 128.0;
    vec4 clip = drawable.light_matrix * vec4(in_position + decimals, height, 1.0);
    // Pack the [0,1] light-space depth (matches the receiver's ndc.z metric). Vulkan NDC z is
    // already [0,1], so the position passes through unmodified (no GL [-1,1] remap, no surface
    // transform — this is the offscreen light-space pass).
    frag_depth01 = clip.z / clip.w;
    gl_Position = clip;
}

)";

    static constexpr auto fragment = R"(

layout(location = 0) in float frag_depth01;
layout(location = 0) out vec4 out_color;

vec4 packDepth(float depth) {
    const float maxPackable = 1.0 - 1.0 / 16581375.0;
    depth = clamp(depth, 0.0, maxPackable);
    const vec4 bitSh = vec4(1.0, 255.0, 65025.0, 16581375.0);
    const vec4 mask  = vec4(1.0/255.0, 1.0/255.0, 1.0/255.0, 0.0);
    vec4 enc = fract(bitSh * depth);
    enc -= enc.yzww * mask;
    return enc;
}

void main() {
    // Pack the [0,1] light-space depth — the exact metric the receiver compares against.
    out_color = packDepth(frag_depth01);
}

)";
};

// Instanced WALL caster. The roof caster (ShadowDepthShader above) casts only the building ROOF on the
// instanced path (sharedTriangles is roof-only there) — so the cast shadow is the footprint projected
// from roof height, DETACHED from the building base. This shader casts the WALLS too: it reconstructs the
// extruded wall quads from the same per-edge OutlineInstance SSBO the visible FillExtrusionInstancedShader
// uses (static unit quad × per-instance footprint edge, t = in_position.y selects base vs height), and
// packs light-space depth like the roof caster. Together the roof+wall casters fill the full building
// volume in the shadow map, so ground shadows reattach to the base (matching the non-instanced GL path,
// whose sharedTriangles already includes walls).
template <>
struct ShaderSource<BuiltIn::ShadowDepthInstancedShader, gfx::Backend::Type::Vulkan> {
    static constexpr const char* name = "ShadowDepthInstancedShader";

    static const std::array<AttributeInfo, 1> attributes;         // static quad pos
    static const std::array<AttributeInfo, 5> instanceAttributes; // outline pos + decimals_ed, color, base, height
    static constexpr std::array<TextureInfo, 0> textures{};

    // Same light-space rasterization convention as the roof caster above: no y-flip, so the
    // backend flips vk::FrontFace for this shader's pipelines.
    static constexpr bool skipsClipSpaceYFlip = true;

    static constexpr auto prelude = shadowDepthShaderPrelude;
    static constexpr auto vertex = R"(

layout(location = 0) in ivec2 in_position; // static unit quad: .x = edge endpoint {0,1}, .y = base/height {0,1}

// color (location 3) is kept in the metadata to anchor the interleaved instance paint buffer, but the
// caster never shades so it is not declared here. base/height are the data-driven instance attributes.
#if !defined(HAS_UNIFORM_u_base)
layout(location = 4) in vec2 in_base;
#endif
#if !defined(HAS_UNIFORM_u_height)
layout(location = 5) in vec2 in_height;
#endif

layout(set = DRAWABLE_UBO_SET_INDEX, binding = idShadowDepthDrawableUBO) uniform ShadowDepthDrawableUBO {
    mat4 light_matrix;
    float base_t;
    float height_t;
    float u_base;
    float u_height;
} drawable;

struct OutlineInstance {
    int pos;
    uint decimals_ed;
};

layout(std430, set = DRAWABLE_UBO_SET_INDEX, binding = idFillExtrusionInstancedDrawableUBO) readonly buffer FillExtrusionInstanceVector {
    OutlineInstance instance[];
} instanceVector;

layout(location = 0) out float frag_depth01;

void main() {
    // Discarded instance (the ring-closing edge): collapse to a degenerate point so it casts nothing.
    if (mod(unpack_uint(instanceVector.instance[gl_InstanceIndex].decimals_ed).x, 2.0) > 0.0) {
        frag_depth01 = 0.0;
        gl_Position = vec4(0.0);
        return;
    }

#if defined(HAS_UNIFORM_u_base)
    float base = max(drawable.u_base, 0.0);
#else
    float base = max(unpack_mix_float(in_base, drawable.base_t), 0.0);
#endif
#if defined(HAS_UNIFORM_u_height)
    float height = max(drawable.u_height, 0.0);
#else
    float height = max(unpack_mix_float(in_height, drawable.height_t), 0.0);
#endif

    // Static quad: pos.y selects base(0)/height(1); pos.x selects the edge's near/far endpoint.
    float t = float(in_position.y);
    float z = (t != 0.0) ? height : base;
    const vec2 endpoint = unpack_int(instanceVector.instance[gl_InstanceIndex + in_position.x].pos);
    const vec2 endpointDecimalsEd = unpack_uint(instanceVector.instance[gl_InstanceIndex + in_position.x].decimals_ed);
    const vec2 decimals = unpack_float(floor(endpointDecimalsEd.x / 2)) / 128.0;
    vec4 worldLocal = vec4(endpoint + decimals, z, 1.0);
    vec4 clip = drawable.light_matrix * worldLocal;
    frag_depth01 = clip.z / clip.w;
    gl_Position = clip;
}

)";

    static constexpr auto fragment = R"(

layout(location = 0) in float frag_depth01;
layout(location = 0) out vec4 out_color;

vec4 packDepth(float depth) {
    const float maxPackable = 1.0 - 1.0 / 16581375.0;
    depth = clamp(depth, 0.0, maxPackable);
    const vec4 bitSh = vec4(1.0, 255.0, 65025.0, 16581375.0);
    const vec4 mask  = vec4(1.0/255.0, 1.0/255.0, 1.0/255.0, 0.0);
    vec4 enc = fract(bitSh * depth);
    enc -= enc.yzww * mask;
    return enc;
}

void main() {
    out_color = packDepth(frag_depth01);
}

)";
};

} // namespace shaders
} // namespace mln
