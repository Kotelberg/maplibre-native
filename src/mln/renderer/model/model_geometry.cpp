#include <mln/renderer/model/model_geometry.hpp>

#include <mln/gfx/color_mode.hpp>
#include <mln/gfx/context.hpp>
#include <mln/gfx/cull_face_mode.hpp>
#include <mln/gfx/drawable_builder.hpp>
#include <mln/gfx/drawable_tweaker.hpp>
#include <mln/gfx/shader_registry.hpp>
#include <mln/gfx/vertex_attribute.hpp>
#include <mln/renderer/layer_group.hpp>
#include <mln/renderer/paint_parameters.hpp>
#include <mln/shaders/custom_geometry_ubo.hpp>
#include <mln/shaders/segment.hpp>
#include <mln/shaders/shader_defines.hpp>
#include <mln/util/convert.hpp>
#include <mln/util/image.hpp>

namespace mln {
namespace model {

using namespace shaders;

namespace {

class ModelGeometryTweaker : public gfx::DrawableTweaker {
public:
    ModelGeometryTweaker(GeometryOptions options_, GeometryTweaker callback_)
        : options(std::move(options_)),
          callback(std::move(callback_)) {}

    void init(gfx::Drawable&) override {}

    void execute(gfx::Drawable& drawable, PaintParameters& parameters) override {
        if (callback) {
            callback(parameters, options);
        }
        const CustomGeometryDrawableUBO drawableUBO = {.matrix = util::cast<float>(options.matrix),
                                                       .color = options.color};
        drawable.mutableUniformBuffers().createOrUpdate(idCustomGeometryDrawableUBO, &drawableUBO, parameters.context);
    }

private:
    GeometryOptions options;
    GeometryTweaker callback;
};

} // namespace

void addGeometry(gfx::Context& context,
                 gfx::ShaderRegistry& shaders,
                 TileLayerGroup& layerGroup,
                 std::shared_ptr<gfx::VertexVector<GeometryVertex>> vertices,
                 std::shared_ptr<gfx::IndexVector<gfx::Triangles>> indices,
                 GeometryOptions options,
                 GeometryTweaker tweaker) {
    auto shader = context.getGenericShader(shaders, "CustomGeometryShader");
    if (!shader || !vertices || !indices) {
        return;
    }

    if (!options.texture) {
        auto image = std::make_shared<PremultipliedImage>(Size(2, 2));
        image->fill(255);
        options.texture = context.createTexture2D();
        options.texture->setImage(std::move(image));
    }

    auto attrs = context.createVertexAttributeArray();
    if (const auto& attr = attrs->set(idCustomGeometryPosVertexAttribute)) {
        attr->setSharedRawData(vertices,
                               offsetof(GeometryVertex, position),
                               /*vertexOffset=*/0,
                               sizeof(GeometryVertex),
                               gfx::AttributeDataType::Float3);
    }
    if (const auto& attr = attrs->set(idCustomGeometryTexVertexAttribute)) {
        attr->setSharedRawData(vertices,
                               offsetof(GeometryVertex, texcoords),
                               /*vertexOffset=*/0,
                               sizeof(GeometryVertex),
                               gfx::AttributeDataType::Float2);
    }

    SegmentVector segments;
    segments.emplace_back(0, 0, vertices->elements(), indices->elements());

    auto builder = context.createDrawableBuilder(geometryDrawableName);
    builder->setShader(std::static_pointer_cast<gfx::ShaderProgramBase>(std::move(shader)));
    builder->setSubLayerIndex(0);
    builder->setEnableDepth(true);
    builder->setDepthType(gfx::DepthMaskType::ReadWrite);
    builder->setIs3D(true);
    builder->setColorMode(gfx::ColorMode::alphaBlended());
    builder->setCullFaceMode(gfx::CullFaceMode::disabled());
    builder->setRenderPass(RenderPass::Translucent);
    builder->setVertexAttributes(std::move(attrs));
    builder->setRawVertices({}, vertices->elements(), gfx::AttributeDataType::Float3);
    builder->setSegments(gfx::Triangles(), std::move(indices), segments.data(), segments.size());
    builder->setTexture(options.texture, idCustomGeometryTexture);
    builder->addTweaker(std::make_shared<ModelGeometryTweaker>(std::move(options), std::move(tweaker)));
    builder->flush(context);

    const OverscaledTileID tileID{0, 0, 0};
    for (auto& drawable : builder->clearDrawables()) {
        drawable->setName(geometryDrawableName);
        drawable->setTileID(tileID);
        layerGroup.addDrawable(RenderPass::Translucent, tileID, std::move(drawable));
    }
}

} // namespace model
} // namespace mln
