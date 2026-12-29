#pragma once

#include <mln/gfx/draw_mode.hpp>
#include <mln/gfx/drawable.hpp>
#include <mln/gfx/index_vector.hpp>
#include <mln/gfx/texture2d.hpp>
#include <mln/gfx/vertex_vector.hpp>
#include <mln/util/color.hpp>
#include <mln/util/mat4.hpp>

#include <array>
#include <functional>
#include <memory>

namespace mln {

class PaintParameters;
class TileLayerGroup;

namespace gfx {
class Context;
class ShaderRegistry;
} // namespace gfx

namespace model {

inline constexpr const char* geometryDrawableName = "model-geometry";

/// One vertex of a baked model mesh, as read by the CustomGeometry shader.
struct GeometryVertex {
    std::array<float, 3> position;
    std::array<float, 2> texcoords;
};

struct GeometryOptions {
    mat4 matrix = matrix::identity4();
    Color color = Color::white();
    gfx::Texture2DPtr texture;
};

/// Called once per frame to update the matrix and color of a geometry drawable.
using GeometryTweaker = std::function<void(const PaintParameters&, GeometryOptions&)>;

/// Add a textured, depth-tested mesh to the layer group. Geometry is in world space, so it is
/// attached to tile {0, 0, 0}. The drawables are named `geometryDrawableName`, so the layer can
/// find and remove them. Does nothing while the shader isn't available yet.
void addGeometry(gfx::Context&,
                 gfx::ShaderRegistry&,
                 TileLayerGroup&,
                 std::shared_ptr<gfx::VertexVector<GeometryVertex>> vertices,
                 std::shared_ptr<gfx::IndexVector<gfx::Triangles>> indices,
                 GeometryOptions options,
                 GeometryTweaker tweaker);

} // namespace model
} // namespace mln
