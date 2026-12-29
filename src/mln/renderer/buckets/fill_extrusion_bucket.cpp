#include <mln/renderer/buckets/fill_extrusion_bucket.hpp>

#include <mln/map/transform_state.hpp>
#include <mln/renderer/bucket_parameters.hpp>
#include <mln/renderer/layers/render_fill_extrusion_layer.hpp>
#include <mln/renderer/render_static_data.hpp>
#include <mln/style/layers/fill_extrusion_layer_impl.hpp>
#include <mln/util/constants.hpp>
#include <mln/util/math.hpp>

#include <variant>

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4244)
#endif

#include <mapbox/earcut.hpp>

#ifdef _MSC_VER
#pragma warning(pop)
#endif

#include <cassert>

namespace mapbox {
namespace util {
template <>
struct nth<0, mln::GeometryCoordinate> {
    static int64_t get(const mln::GeometryCoordinate& t) { return t.x; };
};

template <>
struct nth<1, mln::GeometryCoordinate> {
    static int64_t get(const mln::GeometryCoordinate& t) { return t.y; };
};

template <>
struct nth<0, mln::GeometryCoordinateFloat> {
    static float get(const mln::GeometryCoordinateFloat& t) { return t.x; };
};

template <>
struct nth<1, mln::GeometryCoordinateFloat> {
    static float get(const mln::GeometryCoordinateFloat& t) { return t.y; };
};
} // namespace util
} // namespace mapbox

namespace mln {

using namespace style;

struct GeometryTooLongException : std::exception {};

namespace {

// Rounded footprint corners (the plan-view half of fill-extrusion-edge-radius).
// Sharp building corners are replaced by short arcs, softening silhouettes and
// wall shading. The radius is configured in meters via the
// fill-extrusion-edge-radius layout property and converted to tile units per
// canonical zoom. The vertical top bevel needs shader-side height interaction
// and lands separately.
constexpr double kEarthCircumference = 40075016.686;

// Twice the signed area of a ring (shoelace), operating on the open form; the
// magnitude is unused — only the SIGN matters, as a cheap proxy for winding
// order / orientation.
double ringDoubleSignedArea(const GeometryCoordinates& ring) {
    std::size_t n = ring.size();
    if (n >= 2 && ring.front() == ring.back()) {
        n -= 1;
    }
    double sum = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        const auto& p = ring[i];
        const auto& q = ring[(i + 1) % n];
        sum += static_cast<double>(p.x) * q.y - static_cast<double>(q.x) * p.y;
    }
    return sum;
}

// True if any two non-adjacent edges of a ring cross properly (a strict
// interior crossing; shared endpoints of adjacent edges and mere collinear
// touches don't count). O(n^2) over the ring edges — n is a single building
// footprint (a few dozen points at most after rounding), and this only runs on
// the rounded (radius > 0) path, so the cost is negligible.
bool ringSelfIntersects(const GeometryCoordinates& ring) {
    std::size_t n = ring.size();
    if (n >= 2 && ring.front() == ring.back()) {
        n -= 1;
    }
    if (n < 4) {
        return false;
    }
    const auto orient = [](const GeometryCoordinate& o, const GeometryCoordinate& a, const GeometryCoordinate& b) {
        return (static_cast<double>(a.x) - o.x) * (static_cast<double>(b.y) - o.y) -
               (static_cast<double>(a.y) - o.y) * (static_cast<double>(b.x) - o.x);
    };
    const auto properCross = [&](const GeometryCoordinate& p1,
                                 const GeometryCoordinate& p2,
                                 const GeometryCoordinate& p3,
                                 const GeometryCoordinate& p4) {
        const double d1 = orient(p3, p4, p1);
        const double d2 = orient(p3, p4, p2);
        const double d3 = orient(p1, p2, p3);
        const double d4 = orient(p1, p2, p4);
        return ((d1 > 0 && d2 < 0) || (d1 < 0 && d2 > 0)) && ((d3 > 0 && d4 < 0) || (d3 < 0 && d4 > 0));
    };
    for (std::size_t i = 0; i < n; ++i) {
        const auto& a = ring[i];
        const auto& b = ring[(i + 1) % n];
        for (std::size_t j = i + 2; j < n; ++j) {
            if (i == 0 && j == n - 1) {
                continue; // wrap-adjacent edges share a vertex
            }
            const auto& c = ring[j];
            const auto& d = ring[(j + 1) % n];
            if (properCross(a, b, c, d)) {
                return true;
            }
        }
    }
    return false;
}

GeometryCoordinates roundRingCorners(const GeometryCoordinates& ring, double radiusUnits) {
    // Rings arrive closed (first == last); operate on the open form.
    std::size_t n = ring.size();
    if (n >= 2 && ring.front() == ring.back()) {
        n -= 1;
    }
    if (n < 4) {
        // Triangles keep their sharpness — rounding degenerates them.
        return ring;
    }

    GeometryCoordinates out;
    out.reserve(n * 3 + 1);
    // Arc points are computed in double precision but the vertex/outline format is int16
    // (GeometryCoordinate), so every emitted point is quantized to integer tile units. When two
    // consecutive arc samples (or a short clamped cut) round to the SAME integer coordinate, the
    // segment between them collapses to zero length. Downstream consumers then misbehave: earcut
    // emits sliver/fin triangles on the roof cap, and — the wall-shading bug — a zero-length wall
    // edge has an undefined perpendicular, so its normal degenerates to (0,0,0) (computed in the
    // instanced wall shader from the int16 outline on Metal/Vulkan, or via unit(perp(0)) = NaN in
    // the GL smooth-normal path). A (0,0,0) normal reads as fully turned-away from the light, so
    // that wall facet renders at minimum directional brightness — a hard dark band/sliver next to
    // its correctly-lit neighbours (the Osokorky half-dark wall split; the NYC corner facets/fin).
    // Emit through a dedup that (a) drops a point equal to the previous one (zero-length segment)
    // and (b) collapses an A→B→A back-spike to A (a reversed segment that quantization folded flat).
    // This keeps the quantized ring free of degenerate/reversed edges on EVERY backend; sub-unit
    // POSITION quantization of the surviving points is harmless (the format's inherent resolution).
    const auto emit = [&](int32_t x, int32_t y) {
        const GeometryCoordinate p{static_cast<int16_t>(x), static_cast<int16_t>(y)};
        if (!out.empty() && out.back() == p) {
            return; // zero-length segment: two samples quantized onto the same texel
        }
        if (out.size() >= 2 && out[out.size() - 2] == p) {
            out.pop_back(); // back-spike A→B→A folded flat by quantization: keep A, drop B
            return;
        }
        out.push_back(p);
    };
    for (std::size_t i = 0; i < n; ++i) {
        const auto& prev = ring[(i + n - 1) % n];
        const auto& curr = ring[i];
        const auto& next = ring[(i + 1) % n];

        const Point<double> a = convertPoint<double>(prev);
        const Point<double> b = convertPoint<double>(curr);
        const Point<double> c = convertPoint<double>(next);

        const Point<double> inVec = b - a;
        const Point<double> outVec = c - b;
        const double inLen = std::sqrt(inVec.x * inVec.x + inVec.y * inVec.y);
        const double outLen = std::sqrt(outVec.x * outVec.x + outVec.y * outVec.y);
        if (inLen < 1e-6 || outLen < 1e-6) {
            emit(curr.x, curr.y);
            continue;
        }

        // Skip near-straight corners: rounding them only adds vertices.
        const double cross = inVec.x * outVec.y - inVec.y * outVec.x;
        const double dot = inVec.x * outVec.x + inVec.y * outVec.y;
        const double turn = std::abs(std::atan2(cross, dot));
        if (turn < 0.20) {
            emit(curr.x, curr.y);
            continue;
        }

        // Clamp the cut so adjacent corners never overlap.
        const double cut = std::min({radiusUnits, inLen * 0.5 - 0.5, outLen * 0.5 - 0.5});
        if (cut < 1.0) {
            emit(curr.x, curr.y);
            continue;
        }

        const Point<double> inDir{inVec.x / inLen, inVec.y / inLen};
        const Point<double> outDir{outVec.x / outLen, outVec.y / outLen};
        const Point<double> start = b - inDir * cut;
        const Point<double> end = b + outDir * cut;
        // Quadratic bezier (control point = the original corner) sampled at
        // t = 1/3 and 2/3: enough segments to read round at building scale
        // without exploding vertex counts.
        const Point<double> mid1 = start * (4.0 / 9.0) + b * (4.0 / 9.0) + end * (1.0 / 9.0);
        const Point<double> mid2 = start * (1.0 / 9.0) + b * (4.0 / 9.0) + end * (4.0 / 9.0);

        const auto push = [&](const Point<double>& p) {
            emit(static_cast<int32_t>(std::lround(p.x)), static_cast<int32_t>(std::lround(p.y)));
        };
        push(start);
        push(mid1);
        push(mid2);
        push(end);
    }
    // A ring the dedup shrank below a triangle is degenerate — keep the original faceted corners
    // rather than emit an unrenderable ring.
    if (out.size() < 3) {
        return ring;
    }
    // Restore closure to match the input convention (skip if dedup already left it closed).
    if (ring.front() == ring.back() && !(out.back() == out.front())) {
        out.push_back(out.front());
    }
    // Orientation + self-intersection backstop. The per-corner dedup above folds
    // only an immediate A→B→A back-spike; it cannot see a wider tangle. On small
    // or overzoomed footprints (radiusUnits large relative to a short edge) the
    // quadratic-bezier samples of a SHARP (near-needle) corner quantize into a
    // local zigzag, and the arcs of two nearby sharp corners can cross each
    // other. The result is a self-intersecting — or, at the limit, orientation-
    // reversed — ring that the dedup passes through. Such a ring is poison
    // downstream: earcut emits degenerate/missing roof triangles (roofless
    // buildings) and the wall quads wind inside-out (back-face-culled to hollow
    // "U-trough" shells). This is backend-agnostic (shared bucket geometry) and
    // looks intermittent on device because radiusUnits scales per canonical tile
    // zoom, so it only bites the specific small-footprint tiles a given viewport
    // loads. If rounding produced a ring that reverses orientation or crosses
    // itself, discard it and keep the original faceted footprint: the feature
    // degrades to sharp corners exactly where it cannot round the corner safely
    // (its documented intent), which always renders solid. Measured fallback
    // rate at building scale is ~0.01%, so rounding stays visible everywhere it
    // is geometrically safe.
    const double areaIn = ringDoubleSignedArea(ring);
    const double areaOut = ringDoubleSignedArea(out);
    const bool orientationReversed = (areaIn > 0.0) != (areaOut > 0.0);
    if (areaOut == 0.0 || orientationReversed || ringSelfIntersects(out)) {
        return ring;
    }
    return out;
}

void applyEdgeRadius(GeometryCollection& polygon, const CanonicalTileID& canonical, double radiusM) {
    // Tile units per meter at this canonical zoom (equator approximation is
    // fine for a visual radius).
    const double tileMeters = kEarthCircumference / (1u << canonical.z);
    const double radiusUnits = radiusM * (static_cast<double>(util::EXTENT) / tileMeters);
    if (radiusUnits < 1.5) {
        // Below ~1.5 units the arc collapses to the original corner.
        return;
    }
    for (auto& ring : polygon) {
        ring = roundRingCorners(ring, radiusUnits);
    }
}

} // namespace

FillExtrusionBucket::FillExtrusionBucket(
    const FillExtrusionBucket::PossiblyEvaluatedLayoutProperties& layout_,
    const std::map<std::string, Immutable<style::LayerProperties>>& layerPaintProperties,
    const float zoom,
    const uint32_t /* overscaling */)
    : layout(std::move(layout_)) {
    for (const auto& pair : layerPaintProperties) {
        paintPropertyBinders.emplace(
            std::piecewise_construct,
            std::forward_as_tuple(pair.first),
            std::forward_as_tuple(getEvaluated<FillExtrusionLayerProperties>(pair.second), zoom));
    }
}

FillExtrusionBucket::~FillExtrusionBucket() {
    sharedVertices->release();
}

void FillExtrusionBucket::addFeature(const GeometryTileFeature& feature,
                                     const GeometryCollection& geometry,
                                     const ImagePositions& patternPositions,
                                     const PatternLayerMap& patternDependencies,
                                     std::size_t index,
                                     const CanonicalTileID& canonical) {
    double roundedCornerDistance = layout.get<FillExtrusionRoundedCornerDistance>();

    const auto vertexOffset = vertices.elements();

    for (auto& polygon : classifyRings(geometry)) {
        // Optimize polygons with many interior rings for earcut tessellation.
        limitHoles(polygon, 500);

        // `fill-extrusion-edge-radius` is ours and what the published HataHub styles use; upstream's
        // `fill-extrusion-rounded-corner-distance` cuts, clamps and samples corners differently, so
        // the two are not interchangeable. The edge radius wins if a style sets both.
        const double edgeRadius = layout.get<FillExtrusionEdgeRadius>();
        if (edgeRadius > 0.0) {
            applyEdgeRadius(polygon, canonical, edgeRadius);
        }

        std::variant<GeometryCollection, GeometryCollectionFloat> polyVariant = polygon;
        if (edgeRadius <= 0.0 && roundedCornerDistance > 0) {
            polyVariant = roundPolygonCorners(polygon, roundedCornerDistance);
        }

        std::size_t totalVertices = 0;

        std::visit(
            [&totalVertices](const auto& poly) {
                for (const auto& ring : poly) {
                    totalVertices += ring.size();
                    if (totalVertices > std::numeric_limits<uint16_t>::max()) throw GeometryTooLongException();
                }
            },
            polyVariant);

        if (totalVertices == 0) continue;

        std::vector<uint32_t> flatIndices;
        flatIndices.reserve(totalVertices);

        std::size_t startVertices = vertices.elements();

        if (triangleSegments.empty() || triangleSegments.back().vertexLength + (5 * (totalVertices - 1) + 1) >
                                            std::numeric_limits<uint16_t>::max()) {
            triangleSegments.emplace_back(startVertices, triangles.elements());
        }

        auto& triangleSegment = triangleSegments.back();
        assert(triangleSegment.vertexLength <= std::numeric_limits<uint16_t>::max());
        auto triangleIndex = static_cast<uint16_t>(triangleSegment.vertexLength);

        assert(triangleIndex + (5 * (totalVertices - 1) + 1) <= std::numeric_limits<uint16_t>::max());

        // `n1` and `n2` are the wall normals at each end of the edge (unused when instancing).
        const auto processRingPoints = [&](const Point<double>& p1,
                                           const std::optional<Point<double>>& p2,
                                           [[maybe_unused]] const Point<double>& n1,
                                           [[maybe_unused]] const Point<double>& n2,
                                           std::size_t& edgeDistance) {
#if MLN_USE_FILL_EXTRUSION_INSTANCING
            vertices.emplace_back(layoutVertex(p1, edgeDistance, !p2));
            flatIndices.emplace_back(triangleIndex);
            triangleIndex++;

            if (p2) {
                const size_t dist = util::dist<uint16_t>(p1, *p2);
                if (edgeDistance + dist > static_cast<size_t>(std::numeric_limits<uint16_t>::max())) {
                    edgeDistance = 0;
                }

                edgeDistance += dist;
            }
#else
            vertices.emplace_back(FillExtrusionBucket::layoutVertex(p1, 0, 0, 1, edgeDistance));
            flatIndices.emplace_back(triangleIndex);
            triangleIndex++;

            if (p2) {
                const size_t dist = util::dist<uint16_t>(p1, *p2);
                if (edgeDistance + dist > static_cast<size_t>(std::numeric_limits<uint16_t>::max())) {
                    edgeDistance = 0;
                }

                vertices.emplace_back(FillExtrusionBucket::layoutVertex(*p2, n2.x, n2.y, 0, edgeDistance));
                vertices.emplace_back(FillExtrusionBucket::layoutVertex(*p2, n2.x, n2.y, 1, edgeDistance));

                edgeDistance += dist;

                vertices.emplace_back(FillExtrusionBucket::layoutVertex(p1, n1.x, n1.y, 0, edgeDistance));
                vertices.emplace_back(FillExtrusionBucket::layoutVertex(p1, n1.x, n1.y, 1, edgeDistance));

                // ┌──────┐
                // │ 0  1 │ Counter-Clockwise winding order.
                // │      │ Triangle 1: 0 => 2 => 1
                // │ 2  3 │ Triangle 2: 1 => 2 => 3
                // └──────┘
                triangles.emplace_back(triangleIndex, triangleIndex + 2, triangleIndex + 1);
                triangles.emplace_back(triangleIndex + 1, triangleIndex + 2, triangleIndex + 3);
                triangleIndex += 4;
                triangleSegment.vertexLength += 4;
                triangleSegment.indexLength += 6;
            }
#endif
        };

        std::vector<uint32_t> indices;
        std::visit(
            [&](const auto& poly) {
                for (const auto& ring : poly) {
                    std::size_t nVertices = ring.size();

                    if (nVertices == 0) continue;

                    std::size_t edgeDistance = 0;

#if !MLN_USE_FILL_EXTRUSION_INSTANCING
                    const auto edgeNormal = [&ring](std::size_t edge) {
                        return util::unit(
                            util::perp(convertPoint<double>(ring[edge + 1]) - convertPoint<double>(ring[edge])));
                    };
                    const std::size_t nEdges = nVertices - 1;
                    const bool ringClosed = nVertices > 2 && ring.front() == ring.back();
                    // Crease-aware wall normals for rounded footprints: a facade made of many short
                    // edges would otherwise show facet bands. Average the normals of two edges when the
                    // turn between them is at most 60 degrees; sharper corners stay crisp.
                    constexpr double kCreaseCos = 0.5;
                    const auto blendNormal = [](const Point<double>& base, const Point<double>& other) {
                        return base.x * other.x + base.y * other.y > kCreaseCos ? util::unit(base + other) : base;
                    };
#endif

                    for (std::size_t i = 0; i < nVertices; i++) {
                        const auto p1 = convertPoint<double>(ring[i]);

                        std::optional<Point<double>> p2 = std::nullopt;
                        Point<double> n1{0, 0};
                        Point<double> n2{0, 0};
                        if (i < nVertices - 1) {
                            p2 = convertPoint<double>(ring[i + 1]);
#if !MLN_USE_FILL_EXTRUSION_INSTANCING
                            n1 = n2 = edgeNormal(i);
                            // Without an edge radius the normals stay exactly the stock faceted ones.
                            if (edgeRadius > 0.0) {
                                if (i > 0 || ringClosed) {
                                    n1 = blendNormal(n1, edgeNormal(i > 0 ? i - 1 : nEdges - 1));
                                }
                                if (i + 1 < nEdges || ringClosed) {
                                    n2 = blendNormal(n2, edgeNormal(i + 1 < nEdges ? i + 1 : 0));
                                }
                            }
#endif
                        }
                        processRingPoints(p1, p2, n1, n2, edgeDistance);
                    }
                }

                indices = mapbox::earcut(poly);
            },
            polyVariant);

        std::size_t nIndices = indices.size();
        assert(nIndices % 3 == 0);

        for (std::size_t i = 0; i < nIndices; i += 3) {
            // Counter-Clockwise winding order.
            triangles.emplace_back(static_cast<uint16_t>(flatIndices[indices[i]]),
                                   static_cast<uint16_t>(flatIndices[indices[i + 2]]),
                                   static_cast<uint16_t>(flatIndices[indices[i + 1]]));
        }

        triangleSegment.vertexLength += totalVertices;
        triangleSegment.indexLength += nIndices;

        if (instanceSegments.empty()) {
            instanceSegments.emplace_back(RenderStaticData::fillExtrusionSegment());
        }
        instanceSegments.back().instanceCount += totalVertices;
    }

    for (auto& pair : paintPropertyBinders) {
        const auto it = patternDependencies.find(pair.first);
        if (it != patternDependencies.end()) {
            pair.second.populateVertexVectors(
                feature, vertices.elements(), index, patternPositions, it->second, canonical);
        } else {
            pair.second.populateVertexVectors(feature, vertices.elements(), index, patternPositions, {}, canonical);
        }
    }

    if (retainFeaturesById) {
        const auto vertexCount = vertices.elements() - vertexOffset;
        if (vertexCount > 0) {
            retainFeature(feature, vertexOffset, vertexCount);
        }
    }
}

void FillExtrusionBucket::upload([[maybe_unused]] gfx::UploadPass& uploadPass) {
    uploaded = true;
    // Layout is final: once these are in GPU buffers the CPU copies are dropped, unless the map
    // reads them back to report rendered features.
    if (retainFeaturesById) {
        return;
    }
    sharedVertices->release();
    sharedTriangles->release();
    for (auto& pair : paintPropertyBinders) {
        pair.second.release();
    }
}

bool FillExtrusionBucket::hasData() const {
    return !triangleSegments.empty();
}

float FillExtrusionBucket::getQueryRadius(const RenderLayer& layer) const {
    const auto& evaluated = getEvaluated<FillExtrusionLayerProperties>(layer.evaluatedProperties);
    const std::array<float, 2>& translate = evaluated.get<FillExtrusionTranslate>();
    return util::length(translate[0], translate[1]);
}

void FillExtrusionBucket::update(const FeatureStates& states,
                                 const GeometryTileLayer& layer,
                                 const std::string& layerID,
                                 const ImagePositions& imagePositions) {
    auto it = paintPropertyBinders.find(layerID);
    if (it != paintPropertyBinders.end()) {
        it->second.updateVertexVectors(states, layer, imagePositions);
        uploaded = false;

        sharedVertices->updateModified();
    }
}

std::array<float, 3> FillExtrusionBucket::lightColor(const EvaluatedLight& light) {
    const auto color = light.get<LightColor>();
    return {{color.r, color.g, color.b}};
}

std::array<float, 3> FillExtrusionBucket::lightPosition(const EvaluatedLight& light, const TransformState& state) {
    auto lightPos = light.get<LightPosition>().getCartesian();
    mat3 lightMat;
    matrix::identity(lightMat);
    if (light.get<LightAnchor>() == LightAnchorType::Viewport) {
        matrix::rotate(lightMat, lightMat, -state.getBearing());
    }
    matrix::transformMat3f(lightPos, lightPos, lightMat);
    return lightPos;
}

float FillExtrusionBucket::lightIntensity(const EvaluatedLight& light) {
    return light.get<LightIntensity>();
}

} // namespace mln
