#pragma once

#include <mln/shaders/layer_ubo.hpp>

#if MLN_WITH_PLUGINS
#include <mln/plugin/plugin_api.h>
#endif

#include <algorithm>

namespace mln {
namespace shaders {

// layer SSBOs

static constexpr uint32_t layerSSBOStartId = globalUBOCount;

enum {
    idDrawableReservedVertexOnlyUBO = layerSSBOStartId,
    idDrawableReservedFragmentOnlyUBO,
    drawableReservedUBOCount
};

enum {
    idBackgroundDrawableUBO = idDrawableReservedVertexOnlyUBO, // SSBO
    backgroundLayerSSBOCount = drawableReservedUBOCount
};

enum {
    idCircleDrawableUBO = idDrawableReservedVertexOnlyUBO, // SSBO
    circleLayerSSBOCount = drawableReservedUBOCount
};

enum {
    idColorReliefDrawableUBO = idDrawableReservedVertexOnlyUBO, // SSBO
    idColorReliefTilePropsUBO = drawableReservedUBOCount,       // SSBO
    colorReliefLayerSSBOCount
};

enum {
    idFillDrawableUBO = idDrawableReservedVertexOnlyUBO, // SSBO
    idFillTilePropsUBO = drawableReservedUBOCount,       // SSBO
    fillLayerSSBOCount
};

enum {
    idFillExtrusionDrawableUBO = idDrawableReservedVertexOnlyUBO, // SSBO
    idFillExtrusionTilePropsUBO = drawableReservedUBOCount,       // both SSBO and UBO?
    fillExtrusionLayerSSBOCount
};

enum {
    idHeatmapDrawableUBO = idDrawableReservedVertexOnlyUBO, // SSBO
    heatmapLayerSSBOCount = drawableReservedUBOCount
};

enum {
    idHillshadeDrawableUBO = idDrawableReservedVertexOnlyUBO,    // SSBO
    idHillshadeTilePropsUBO = idDrawableReservedFragmentOnlyUBO, // SSBO
    hillshadeLayerSSBOCount = drawableReservedUBOCount
};

enum {
    idLineDrawableUBO = idDrawableReservedVertexOnlyUBO,    // SSBO
    idLineTilePropsUBO = idDrawableReservedFragmentOnlyUBO, // SSBO
    lineLayerSSBOCount = drawableReservedUBOCount
};

enum {
    idRasterDrawableUBO = idDrawableReservedVertexOnlyUBO, // SSBO
    rasterLayerSSBOCount = drawableReservedUBOCount
};

enum {
    idSymbolDrawableUBO = idDrawableReservedVertexOnlyUBO,    // SSBO
    idSymbolTilePropsUBO = idDrawableReservedFragmentOnlyUBO, // SSBO
    symbolLayerSSBOCount = drawableReservedUBOCount
};

// layer UBOs
static constexpr uint32_t layerUBOStartId = std::max({static_cast<uint32_t>(drawableReservedUBOCount),
                                                      static_cast<uint32_t>(backgroundLayerSSBOCount),
                                                      static_cast<uint32_t>(circleLayerSSBOCount),
                                                      static_cast<uint32_t>(fillLayerSSBOCount),
                                                      static_cast<uint32_t>(fillExtrusionLayerSSBOCount),
                                                      static_cast<uint32_t>(heatmapLayerSSBOCount),
                                                      static_cast<uint32_t>(hillshadeLayerSSBOCount),
                                                      static_cast<uint32_t>(colorReliefLayerSSBOCount),
                                                      static_cast<uint32_t>(lineLayerSSBOCount),
                                                      static_cast<uint32_t>(rasterLayerSSBOCount),
                                                      static_cast<uint32_t>(symbolLayerSSBOCount)});

#if MLN_RENDER_BACKEND_VULKAN
#define getEnumValue(packed, unpacked) unpacked
#else
#define getEnumValue(packed, unpacked) packed
#endif

enum {
    idBackgroundPropsUBO = getEnumValue(backgroundLayerSSBOCount, layerUBOStartId),
    backgroundLayerUBOCount
};

enum {
    idCircleEvaluatedPropsUBO = getEnumValue(circleLayerSSBOCount, layerUBOStartId),
    circleLayerUBOCount
};

enum {
    idColorReliefEvaluatedPropsUBO = getEnumValue(colorReliefLayerSSBOCount, layerUBOStartId),
    colorReliefLayerUBOCount
};

enum {
    idFillEvaluatedPropsUBO = getEnumValue(fillLayerSSBOCount, layerUBOStartId),
    fillLayerUBOCount
};

enum {
    idFillExtrusionPropsUBO = getEnumValue(fillExtrusionLayerSSBOCount, layerUBOStartId),
    fillExtrusionLayerUBOCount
};

enum {
    idHeatmapEvaluatedPropsUBO = getEnumValue(heatmapLayerSSBOCount, layerUBOStartId),
    heatmapLayerUBOCount
};

enum {
    idHeatmapTexturePropsUBO = getEnumValue(drawableReservedUBOCount, layerUBOStartId),
    heatmapTextureUBOCount
};

enum {
    idHillshadeEvaluatedPropsUBO = getEnumValue(hillshadeLayerSSBOCount, layerUBOStartId),
    hillshadeLayerUBOCount
};

enum {
    idLineEvaluatedPropsUBO = getEnumValue(lineLayerSSBOCount, layerUBOStartId),
    idLineExpressionUBO,
    lineLayerUBOCount
};

enum {
    idRasterEvaluatedPropsUBO = getEnumValue(rasterLayerSSBOCount, layerUBOStartId),
    rasterLayerUBOCount
};

enum {
    idSymbolEvaluatedPropsUBO = getEnumValue(symbolLayerSSBOCount, layerUBOStartId),
    symbolLayerUBOCount
};

// drawable SSBOs

static constexpr uint32_t drawableSSBOStartId = std::max({static_cast<uint32_t>(backgroundLayerUBOCount),
                                                          static_cast<uint32_t>(circleLayerUBOCount),
                                                          static_cast<uint32_t>(colorReliefLayerUBOCount),
                                                          static_cast<uint32_t>(fillLayerUBOCount),
                                                          static_cast<uint32_t>(fillExtrusionLayerUBOCount),
                                                          static_cast<uint32_t>(heatmapLayerUBOCount),
                                                          static_cast<uint32_t>(hillshadeLayerUBOCount),
                                                          static_cast<uint32_t>(lineLayerUBOCount),
                                                          static_cast<uint32_t>(rasterLayerUBOCount),
                                                          static_cast<uint32_t>(symbolLayerUBOCount)});

enum {
    idFillPosVertexDrawableUBO = getEnumValue(fillLayerUBOCount, drawableSSBOStartId),
    idFillNeighborVertexDrawableUBO,
    idFillDataVertexDrawableUBO,
    fillDrawableSSBOCount
};

enum {
#if MLN_USE_FILL_EXTRUSION_INSTANCING
    idFillExtrusionInstancedDrawableUBO = getEnumValue(fillExtrusionLayerUBOCount, drawableSSBOStartId),
#endif
    fillExtrusionDrawableSSBOCount
};

enum {
#if MLN_USE_SYMBOL_INSTANCING
    idSymbolInstancedDrawableUBO = getEnumValue(symbolLayerUBOCount, drawableSSBOStartId),
    idSymbolDynamicInstancedDrawableUBO,
    idSymbolOpacityInstancedDrawableUBO,
    idSymbolDataInstancedDrawableUBO,
#endif
    symbolDrawableSSBOCount
};

// drawable UBOs

static constexpr uint32_t drawableUBOStartId = std::max({static_cast<uint32_t>(drawableSSBOStartId),
                                                         static_cast<uint32_t>(fillDrawableSSBOCount),
                                                         static_cast<uint32_t>(fillExtrusionDrawableSSBOCount),
                                                         static_cast<uint32_t>(symbolDrawableSSBOCount)});

enum {
    backgroundUBOCount = getEnumValue(backgroundLayerUBOCount, drawableUBOStartId)
};

enum {
    circleUBOCount = getEnumValue(circleLayerUBOCount, drawableUBOStartId)
};

enum {
    idCollisionDrawableUBO = getEnumValue(idDrawableReservedVertexOnlyUBO, drawableUBOStartId), // UBO
    idCollisionTilePropsUBO = getEnumValue(drawableReservedUBOCount, idCollisionDrawableUBO + 1),
    collisionUBOCount
};

enum {
    idClippingMaskUBO = getEnumValue(idDrawableReservedVertexOnlyUBO, drawableUBOStartId),
    clippingMaskUBOCount = getEnumValue(drawableReservedUBOCount, idClippingMaskUBO + 1)
};

enum {
    colorReliefUBOCount = getEnumValue(colorReliefLayerUBOCount, drawableUBOStartId)
};

enum {
    idCustomGeometryDrawableUBO = getEnumValue(drawableReservedUBOCount, drawableUBOStartId), // UBO
    customGeometryUBOCount
};

enum {
    idShadowDepthDrawableUBO = getEnumValue(drawableReservedUBOCount, drawableUBOStartId), // UBO
    shadowDepthUBOCount
};

enum {
    idFillExtrusionShadowDrawableUBO = getEnumValue(idDrawableReservedVertexOnlyUBO, drawableUBOStartId),
    // Receiver PROPS is a LAYER-LEVEL UBO (Vulkan id in the layer range, one slot ABOVE the plain
    // FillExtrusionPropsUBO the walls use so the two never collide in the shared layer descriptor set):
    // it is uploaded once per layer per frame, so it is present for EVERY receiver roof drawable in the
    // layer group's shared binding — even a drawable the per-drawable tweaker visitor skips (a
    // transiently stale tweaker ref / missing binders during layer-group churn, see the skip note in
    // shadow_tweakers.cpp). A per-drawable slot would be the dummy zero buffer for a skipped drawable
    // (opacity 0 -> transparent roof). Only the Vulkan (unpacked) id moves to the layer range; the
    // Metal/GL (packed) id is unchanged — those backends already upload props at the layer level and
    // reach the receiver by flat buffer index (Metal) / named block (GL), so nothing shifts there.
    idFillExtrusionShadowPropsUBO = getEnumValue(drawableReservedUBOCount, layerUBOStartId + 1),
    fillExtrusionShadowUBOCount
};
// Vulkan: the receiver props sits in layer UBO slot 1 (one above FillExtrusionPropsUBO), so the shared
// layer descriptor set must be wide enough to bind it. Guaranteed today (the line layer already declares
// two layer UBOs); this static_assert fails loudly if a future edit shrinks the layer UBO range.
static_assert(fillExtrusionShadowUBOCount <= drawableSSBOStartId,
              "FillExtrusionShadowPropsUBO layer slot exceeds the layer descriptor set capacity");

enum {
    idGroundShadowDrawableUBO = getEnumValue(idDrawableReservedVertexOnlyUBO, drawableUBOStartId),
    idGroundShadowPropsUBO = getEnumValue(drawableReservedUBOCount, idGroundShadowDrawableUBO + 1),
    groundShadowUBOCount
};

enum {
    idModelBloomDrawableUBO = getEnumValue(drawableReservedUBOCount, drawableUBOStartId), // UBO
    modelBloomUBOCount
};

enum {
    idDebugUBO = getEnumValue(drawableReservedUBOCount, drawableUBOStartId), // UBO
    debugUBOCount
};

enum {
    fillUBOCount = getEnumValue(fillLayerUBOCount, drawableUBOStartId)
};

enum {
    fillExtrusionUBOCount = getEnumValue(fillExtrusionLayerUBOCount, drawableUBOStartId)
};

enum {
    heatmapUBOCount = getEnumValue(heatmapLayerUBOCount, drawableUBOStartId)
};

enum {
    idHillshadePrepareDrawableUBO = getEnumValue(idDrawableReservedVertexOnlyUBO, drawableUBOStartId),          // UBO
    idHillshadePrepareTilePropsUBO = getEnumValue(drawableReservedUBOCount, idHillshadePrepareDrawableUBO + 1), // UBO
    hillshadePrepareUBOCount
};

enum {
    hillshadeUBOCount = getEnumValue(hillshadeLayerUBOCount, drawableUBOStartId)
};

enum {
    lineUBOCount = getEnumValue(lineLayerUBOCount, drawableUBOStartId)
};

enum {
    idLocationIndicatorDrawableUBO = getEnumValue(drawableReservedUBOCount, drawableUBOStartId), // UBO
    locationIndicatorUBOCount
};

enum {
    rasterUBOCount = getEnumValue(rasterLayerUBOCount, drawableUBOStartId)
};

enum {
    symbolUBOCount = getEnumValue(symbolLayerUBOCount, drawableUBOStartId)
};

enum {
    idWideVectorUniformsUBO = getEnumValue(idDrawableReservedVertexOnlyUBO, drawableUBOStartId),         // UBO
    idWideVectorUniformWideVecUBO = getEnumValue(drawableReservedUBOCount, idWideVectorUniformsUBO + 1), // UBO
    wideVectorUBOCount
};

#undef getEnumValue

static constexpr uint32_t maxUBOCountPerShader = std::max({static_cast<uint32_t>(backgroundUBOCount),
                                                           static_cast<uint32_t>(circleUBOCount),
                                                           static_cast<uint32_t>(clippingMaskUBOCount),
                                                           static_cast<uint32_t>(collisionUBOCount),
                                                           static_cast<uint32_t>(colorReliefUBOCount),
                                                           static_cast<uint32_t>(customGeometryUBOCount),
                                                           static_cast<uint32_t>(shadowDepthUBOCount),
                                                           static_cast<uint32_t>(fillExtrusionShadowUBOCount),
                                                           static_cast<uint32_t>(groundShadowUBOCount),
                                                           static_cast<uint32_t>(debugUBOCount),
                                                           static_cast<uint32_t>(fillUBOCount),
                                                           static_cast<uint32_t>(fillExtrusionUBOCount),
                                                           static_cast<uint32_t>(heatmapTextureUBOCount),
                                                           static_cast<uint32_t>(heatmapUBOCount),
                                                           static_cast<uint32_t>(hillshadePrepareUBOCount),
                                                           static_cast<uint32_t>(hillshadeUBOCount),
                                                           static_cast<uint32_t>(lineUBOCount),
                                                           static_cast<uint32_t>(locationIndicatorUBOCount),
                                                           static_cast<uint32_t>(rasterUBOCount),
                                                           static_cast<uint32_t>(symbolUBOCount),
                                                           static_cast<uint32_t>(wideVectorUBOCount)});

static constexpr uint32_t maxSSBOCountPerLayer = layerUBOStartId - layerSSBOStartId;
static constexpr uint32_t maxUBOCountPerLayer = drawableSSBOStartId - layerUBOStartId;

static constexpr uint32_t maxSSBOCountPerDrawable = drawableUBOStartId - drawableSSBOStartId;
static constexpr uint32_t maxUBOCountPerDrawable = maxUBOCountPerShader - drawableUBOStartId;

// Texture defines
enum {
    idBackgroundImageTexture,
    backgroundTextureCount
};

enum {
    circleTextureCount
};

enum {
    clippingMaskTextureCount
};

enum {
    collisionTextureCount
};

enum {
    idCustomGeometryTexture,
    customGeometryTextureCount
};

enum { shadowDepthTextureCount }; // depth-only caster: no textures

// One shadow texture per cascade (cascaded shadow maps). Slots are consecutive from 0 so the render
// layer binds cascade c to idFillExtrusionShadowTexture0 + c; the count is the max cascade count.
enum {
    idFillExtrusionShadowTexture0,
    idFillExtrusionShadowTexture1,
    idFillExtrusionShadowTexture2,
    idFillExtrusionShadowTexture3,
    fillExtrusionShadowTextureCount
};

enum {
    idGroundShadowTexture0,
    idGroundShadowTexture1,
    idGroundShadowTexture2,
    idGroundShadowTexture3,
    groundShadowTextureCount
};

enum {
    idModelBloomImageTexture,
    modelBloomTextureCount
};

enum {
    idDebugOverlayTexture,
    debugTextureCount
};

enum {
    idFillImageTexture,
    fillTextureCount
};

enum {
    idFillExtrusionImageTexture,
    fillExtrusionTextureCount
};

enum {
    idHeatmapImageTexture,
    idHeatmapColorRampTexture,
    heatmapTextureCount
};

enum {
    idHillshadeImageTexture,
    hillshadeTextureCount
};

enum {
    idColorReliefImageTexture,
    idColorReliefElevationStopsTexture,
    idColorReliefColorStopsTexture,
    colorReliefTextureCount
};

enum {
    idLocationIndicatorTexture,
    locationIndicatorTextureCount
};

enum {
    idLineImageTexture,
    idLineDashTexture,
    lineTextureCount
};

enum {
    idRasterImage0Texture,
    idRasterImage1Texture,
    rasterTextureCount
};

enum {
    idSymbolImageTexture,
    idSymbolImageIconTexture,
    symbolTextureCount
};

static constexpr uint32_t maxTextureCountPerShader = std::max({static_cast<uint32_t>(backgroundTextureCount),
                                                               static_cast<uint32_t>(circleTextureCount),
                                                               static_cast<uint32_t>(clippingMaskTextureCount),
                                                               static_cast<uint32_t>(collisionTextureCount),
                                                               static_cast<uint32_t>(customGeometryTextureCount),
                                                               static_cast<uint32_t>(shadowDepthTextureCount),
                                                               static_cast<uint32_t>(fillExtrusionShadowTextureCount),
                                                               static_cast<uint32_t>(groundShadowTextureCount),
                                                               static_cast<uint32_t>(debugTextureCount),
                                                               static_cast<uint32_t>(fillTextureCount),
                                                               static_cast<uint32_t>(fillExtrusionTextureCount),
                                                               static_cast<uint32_t>(heatmapTextureCount),
                                                               static_cast<uint32_t>(hillshadeTextureCount),
                                                               static_cast<uint32_t>(colorReliefTextureCount),
                                                               static_cast<uint32_t>(lineTextureCount),
                                                               static_cast<uint32_t>(locationIndicatorTextureCount),
                                                               static_cast<uint32_t>(rasterTextureCount),
                                                               static_cast<uint32_t>(symbolTextureCount)});

// Vertex attribute defines
enum {
    idBackgroundPosVertexAttribute,
    backgroundVertexAttributeCount
};

enum {
    idCirclePosVertexAttribute,

    // Data driven
    idCircleColorVertexAttribute,
    idCircleRadiusVertexAttribute,
    idCircleBlurVertexAttribute,
    idCircleOpacityVertexAttribute,
    idCircleStrokeColorVertexAttribute,
    idCircleStrokeWidthVertexAttribute,
    idCircleStrokeOpacityVertexAttribute,

    circleVertexAttributeCount
};

enum {
    idClippingMaskPosVertexAttribute,
    clippingMaskVertexAttributeCount
};

enum {
    idCollisionPosVertexAttribute,
    idCollisionAnchorPosVertexAttribute,
    idCollisionExtrudeVertexAttribute,
    idCollisionPlacedVertexAttribute,
    idCollisionShiftVertexAttribute,
    collisionVertexAttributeCount
};

enum {
    idCustomGeometryPosVertexAttribute,
    idCustomGeometryTexVertexAttribute,
    customGeometryVertexAttributeCount
};

enum {
    idShadowDepthPosVertexAttribute,
    idShadowDepthBaseVertexAttribute,
    idShadowDepthHeightVertexAttribute,
    shadowDepthVertexAttributeCount
};

enum {
    idGroundShadowPosVertexAttribute,
    groundShadowVertexAttributeCount
};

enum {
    idModelBloomPosVertexAttribute,
    modelBloomVertexAttributeCount
};

enum {
    idDebugPosVertexAttribute,
    debugVertexAttributeCount
};

enum {
    idFillPosVertexAttribute,
    idFillNeighborVertexAttribute,
    idFillTriangleIndicesAttribute,

    // Data driven
    idFillColorVertexAttribute,
    idFillOpacityVertexAttribute,
    idFillOutlineColorVertexAttribute,
    idFillPatternFromVertexAttribute,
    idFillPatternToVertexAttribute,

    fillVertexAttributeCount
};

enum {
    idFillExtrusionPosVertexAttribute,
    idFillExtrusionDecimalsEdAttribute,

#if MLN_USE_FILL_EXTRUSION_INSTANCING
    idFillExtrusionOutlinePosAttribute,
#else
    idFillExtrusionNormal2DVertexAttribute,
#endif

    // Data driven
    idFillExtrusionBaseVertexAttribute,
    idFillExtrusionColorVertexAttribute,
    idFillExtrusionHeightVertexAttribute,
    idFillExtrusionPatternFromVertexAttribute,
    idFillExtrusionPatternToVertexAttribute,

    fillExtrusionVertexAttributeCount
};

enum {
    idHeatmapPosVertexAttribute,

    // Data driven
    idHeatmapWeightVertexAttribute,
    idHeatmapRadiusVertexAttribute,

    heatmapVertexAttributeCount
};

enum {
    idHillshadePosVertexAttribute,
    idHillshadeTexturePosVertexAttribute,
    hillshadeVertexAttributeCount
};

enum {
    idColorReliefPosVertexAttribute,
    idColorReliefTexturePosVertexAttribute,
    colorReliefVertexAttributeCount
};

enum {
    idLinePosNormalVertexAttribute,
    idLineDataVertexAttribute,

    // Data driven
    idLineColorVertexAttribute,
    idLineBlurVertexAttribute,
    idLineOpacityVertexAttribute,
    idLineGapWidthVertexAttribute,
    idLineOffsetVertexAttribute,
    idLineWidthVertexAttribute,
    idLineFloorWidthVertexAttribute,
    idLinePatternFromVertexAttribute,
    idLinePatternToVertexAttribute,

    lineVertexAttributeCount
};

enum {
    idLocationIndicatorPosVertexAttribute,
    idLocationIndicatorTexVertexAttribute,
    locationIndicatorVertexAttributeCount
};

enum {
    idRasterPosVertexAttribute,
    idRasterTexturePosVertexAttribute,
    rasterVertexAttributeCount
};

enum {
#if MLN_USE_SYMBOL_INSTANCING
    idSymbolPosAttribute,

    idSymbolSortedInstanceAttribute,

    idSymbolPosScaleAttribute,
    idSymbolOffsetTlTrAttribute,
    idSymbolOffsetBlBrAttribute,
    idSymbolTextureRectAttribute,
    idSymbolPixelOffsetAttribute,
    idSymbolSizeSdfAttribute,
#else
    idSymbolPosOffsetAttribute,
    idSymbolDataAttribute,
    idSymbolPixelOffsetAttribute,
#endif

    idSymbolProjectedPosAttribute,
    idSymbolFadeOpacityAttribute,

    // Data driven
    idSymbolOpacityAttribute,
    idSymbolColorAttribute,
    idSymbolHaloColorAttribute,
    idSymbolHaloWidthAttribute,
    idSymbolHaloBlurAttribute,

    symbolAttributeCount
};

enum {
    idWideVectorScreenPos,
    idWideVectorColor,
    idWideVectorIndex,

    wideVectorAttributeCount
};

enum {
    idWideVectorInstanceCenter,
    idWideVectorInstanceColor,
    idWideVectorInstancePrevious,
    idWideVectorInstanceNext,

    wideVectorInstanceAttributeCount
};

static constexpr uint32_t maxAttributeCountPerShader = std::max({
#if MLN_WITH_PLUGINS
    static_cast<uint32_t>(MLN_PLUGIN_MAX_VERTEX_ATTRIBUTES),
#endif
    static_cast<uint32_t>(backgroundVertexAttributeCount),
    static_cast<uint32_t>(circleVertexAttributeCount),
    static_cast<uint32_t>(clippingMaskVertexAttributeCount),
    static_cast<uint32_t>(collisionVertexAttributeCount),
    static_cast<uint32_t>(customGeometryVertexAttributeCount),
    static_cast<uint32_t>(shadowDepthVertexAttributeCount),
    static_cast<uint32_t>(groundShadowVertexAttributeCount),
    static_cast<uint32_t>(debugVertexAttributeCount),
    static_cast<uint32_t>(fillVertexAttributeCount),
    static_cast<uint32_t>(fillExtrusionVertexAttributeCount),
    static_cast<uint32_t>(heatmapVertexAttributeCount),
    static_cast<uint32_t>(hillshadeVertexAttributeCount),
    static_cast<uint32_t>(colorReliefVertexAttributeCount),
    static_cast<uint32_t>(lineVertexAttributeCount),
    static_cast<uint32_t>(locationIndicatorVertexAttributeCount),
    static_cast<uint32_t>(rasterVertexAttributeCount),
    static_cast<uint32_t>(symbolAttributeCount),
    static_cast<uint32_t>(wideVectorAttributeCount),
    static_cast<uint32_t>(wideVectorInstanceAttributeCount),
});

} // namespace shaders
} // namespace mln
