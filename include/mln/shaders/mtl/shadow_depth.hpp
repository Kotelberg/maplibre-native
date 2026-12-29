#pragma once

#include <mln/shaders/shadow_depth_ubo.hpp>
#include <mln/shaders/shader_source.hpp>
#include <mln/shaders/mtl/shader_program.hpp>
#include <mln/shaders/layer_ubo.hpp>

namespace mln {
namespace shaders {

// The roof caster draws the bucket's footprint triangles. A roof is always the top of the building, so
// its z is the height. The wall caster below draws one quad per footprint edge.
constexpr auto shadowDepthShaderPrelude = R"(

enum {
    idShadowDepthDrawableUBO = drawableReservedUBOCount,
    shadowDepthUBOCount
};

struct alignas(16) ShadowDepthDrawableUBO {
    /*  0 */ float4x4 light_matrix;
    /* 64 */ float base_t;
    /* 68 */ float height_t;
    /* 72 */ float u_base;
    /* 76 */ float u_height;
    /* 80 */
};
static_assert(sizeof(ShadowDepthDrawableUBO) == 5 * 16, "wrong size");

)";

template <>
struct ShaderSource<BuiltIn::ShadowDepthShader, gfx::Backend::Type::Metal> {
    static constexpr auto name = "ShadowDepthShader";
    static constexpr auto vertexMainFunction = "vertexMain";
    static constexpr auto fragmentMainFunction = "fragmentMain";

    static const std::array<AttributeInfo, 3> attributes; // pos, decimals_ed, height
    static constexpr std::array<AttributeInfo, 0> instanceAttributes{};
    static constexpr std::array<TextureInfo, 0> textures{};

    static constexpr auto prelude = shadowDepthShaderPrelude;
    static constexpr auto source = R"(

struct VertexStage {
    short2 pos [[attribute(0)]];
    ushort2 decimals_ed [[attribute(1)]];
#if !defined(HAS_UNIFORM_u_height)
    float2 height [[attribute(2)]];
#endif
};

struct FragmentStage {
    float4 position [[position, invariant]];
    // The light-clip position, passed through so the fragment can pack ndc.z = z/w —
    // the SAME metric the receiver computes (shadow_pos.z/shadow_pos.w). Packing
    // [[position]].z instead would store window-space depth (remapped through the
    // viewport depth range), which the receiver does not undo → systematic mismatch.
    float4 lightClip;
};

float4 packDepth(float depth) {
    const float maxPackable = 1.0 - 1.0 / 16581375.0;
    depth = clamp(depth, 0.0, maxPackable);
    const float4 bitSh = float4(1.0, 255.0, 65025.0, 16581375.0);
    const float4 mask  = float4(1.0/255.0, 1.0/255.0, 1.0/255.0, 0.0);
    float4 enc = fract(bitSh * depth);
    enc -= enc.yzww * mask;
    return enc;
}

FragmentStage vertex vertexMain(thread const VertexStage vertx [[stage_in]],
                                device const ShadowDepthDrawableUBO& drawable [[buffer(idShadowDepthDrawableUBO)]]) {
    // Match the visible FE / receiver vertex EXACTLY so the caster co-locates with the
    // building you see: same constant in the uniform branch, same per-vertex
    // interpolation factor (NOT a hardcoded 0.0) in the data-driven branch.
#if defined(HAS_UNIFORM_u_height)
    const float height = max(drawable.u_height, 0.0);
#else
    const float height = max(unpack_mix_float(vertx.height, drawable.height_t), 0.0);
#endif
    const float2 decimals = unpack_float(float(vertx.decimals_ed.x / 2)) / 128.0;
    const float4 clip = drawable.light_matrix * float4(float2(vertx.pos) + decimals, height, 1.0);
    return { .position = clip, .lightClip = clip };
}

half4 fragment fragmentMain(FragmentStage in [[stage_in]]) {
    // Pack ndc.z = z/w — the exact metric the receiver compares against. (A seam-probe confirmed
    // [[position]].z == lightClip.z/lightClip.w exactly, so window-space depth and this packed metric
    // agree; the hardware LessEqual test selects the same nearest caster the receiver compares.)
    return half4(packDepth(in.lightClip.z / in.lightClip.w));
}
)";
};

// Instanced WALL caster. The roof caster (ShadowDepthShader above) casts only the building ROOF on the
// instanced path (sharedTriangles is roof-only there) — so the cast shadow is the footprint projected
// from roof height, DETACHED from the building base. This shader casts the WALLS too: it reconstructs the
// extruded wall quads from the same per-edge OutlineInstance buffer the visible FillExtrusionInstancedShader
// uses (static unit quad × per-instance footprint edge, t = vertx.pos.y selects base vs height), and packs
// light-space depth like the roof caster. Together the roof+wall casters fill the full building volume in
// the shadow map, so ground shadows reattach to the base (matching the non-instanced path, whose
// sharedTriangles already includes walls).
template <>
struct ShaderSource<BuiltIn::ShadowDepthInstancedShader, gfx::Backend::Type::Metal> {
    static constexpr auto name = "ShadowDepthInstancedShader";
    static constexpr auto vertexMainFunction = "vertexMain";
    static constexpr auto fragmentMainFunction = "fragmentMain";

    static const std::array<AttributeInfo, 1> attributes;         // static quad pos
    static const std::array<AttributeInfo, 5> instanceAttributes; // outline pos + decimals_ed, color, base, height
    static constexpr std::array<TextureInfo, 0> textures{};

    static constexpr auto prelude = shadowDepthShaderPrelude;
    static constexpr auto source = R"(

struct VertexStage {
    short2 pos [[attribute(0)]];
#if !defined(HAS_UNIFORM_u_base)
    float2 base [[attribute(4)]];
#endif
#if !defined(HAS_UNIFORM_u_height)
    float2 height [[attribute(5)]];
#endif
};

struct OutlineInstance {
    short2 pos;
    ushort2 decimals_ed;
};

struct FragmentStage {
    float4 position [[position, invariant]];
    float4 lightClip;
};

float4 packDepth(float depth) {
    const float maxPackable = 1.0 - 1.0 / 16581375.0;
    depth = clamp(depth, 0.0, maxPackable);
    const float4 bitSh = float4(1.0, 255.0, 65025.0, 16581375.0);
    const float4 mask  = float4(1.0/255.0, 1.0/255.0, 1.0/255.0, 0.0);
    float4 enc = fract(bitSh * depth);
    enc -= enc.yzww * mask;
    return enc;
}

FragmentStage vertex vertexMain(thread const VertexStage vertx [[stage_in]],
                                device const ShadowDepthDrawableUBO& drawable [[buffer(idShadowDepthDrawableUBO)]],
                                uint instanceID [[ instance_id ]],
                                device const OutlineInstance* outline [[buffer(shadowDepthUBOCount + 1)]]) {
    // Discarded instance (the ring-closing edge): collapse to a degenerate point so it casts nothing.
    if (outline[instanceID].decimals_ed.x & 1) {
        return { .position = float4(0.0), .lightClip = float4(0.0) };
    }
#if defined(HAS_UNIFORM_u_base)
    const float base = max(drawable.u_base, 0.0);
#else
    const float base = max(unpack_mix_float(vertx.base, drawable.base_t), 0.0);
#endif
#if defined(HAS_UNIFORM_u_height)
    const float height = max(drawable.u_height, 0.0);
#else
    const float height = max(unpack_mix_float(vertx.height, drawable.height_t), 0.0);
#endif
    // Static quad: pos.y selects base(0)/height(1); pos.x selects the edge's near/far endpoint.
    const float t = float(vertx.pos.y);
    const float z = (t != 0.0) ? height : base;
    const OutlineInstance endpoint = outline[instanceID + vertx.pos.x];
    const float2 decimals = unpack_float(float(endpoint.decimals_ed.x / 2)) / 128.0;
    const float4 worldLocal = float4(float2(endpoint.pos) + decimals, z, 1.0);
    const float4 clip = drawable.light_matrix * worldLocal;
    return { .position = clip, .lightClip = clip };
}

half4 fragment fragmentMain(FragmentStage in [[stage_in]]) {
    return half4(packDepth(in.lightClip.z / in.lightClip.w));
}
)";
};

} // namespace shaders
} // namespace mln
