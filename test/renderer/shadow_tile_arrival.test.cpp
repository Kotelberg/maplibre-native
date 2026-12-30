#include <mln/test/map_adapter.hpp>
#include <mln/test/stub_file_source.hpp>
#include <mln/test/stub_map_observer.hpp>
#include <mln/test/util.hpp>

#include <mln/gfx/backend_scope.hpp>
#include <mln/gfx/headless_frontend.hpp>
#include <mln/map/camera.hpp>
#include <mln/map/map_options.hpp>
#include <mln/style/conversion/json.hpp>
#include <mln/style/conversion/layer.hpp>
#include <mln/style/layer.hpp>
#include <mln/style/sources/custom_geometry_source.hpp>
#include <mln/style/sources/geojson_source.hpp>
#include <mln/style/style.hpp>
#include <mln/tile/tile_id.hpp>
#include <mln/util/geojson.hpp>
#include <mln/util/image.hpp>
#include <mln/util/run_loop.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace mln;

namespace {

constexpr double zoom = 15.5;
constexpr Size size{256, 512};

// Degrees of longitude (and close to the equator of latitude too) of one picture point
const double degreesPerPixel = 360.0 / (512.0 * std::exp2(zoom));

// The tiles on both sides of the meridian 0, north of the equator. The camera looks at the middle of their height.
const CanonicalTileID west{15, 16383, 16383};
const CanonicalTileID east{15, 16384, 16383};

using FeatureCollection = mapbox::feature::feature_collection<double>;

// One tall building, 20 to 60 picture points away from the meridian 0
GeoJSONFeature buildingOf(const CanonicalTileID& tile) {
    const double from = tile == west ? -60 : 20;
    const auto at = [](double x, double y) {
        return mapbox::geometry::point<double>{x * degreesPerPixel, y * degreesPerPixel};
    };
    mapbox::geometry::linear_ring<double> ring{
        at(from, 220), at(from + 40, 220), at(from + 40, 280), at(from, 280), at(from, 220)};
    GeoJSONFeature building{mapbox::geometry::polygon<double>{ring}};
    building.properties["height"] = 120.0;
    building.properties["side"] = std::string(tile == west ? "west" : "east");
    return building;
}

// A source whose tiles arrive when the test says so
std::unique_ptr<style::CustomGeometrySource> sourceOnDemand() {
    style::CustomGeometrySource::Options options;
    options.fetchTileFunction = [](const CanonicalTileID&) {
    };
    options.cancelTileFunction = [](const CanonicalTileID&) {
    };
    options.zoomRange = {15, 15};
    return std::make_unique<style::CustomGeometrySource>("buildings", options);
}

// A source that has all buildings from the start, each only in its own tile
std::unique_ptr<style::GeoJSONSource> sourceWithAll() {
    auto options = makeMutable<style::GeoJSONOptions>();
    options->buffer = 0;
    auto source = std::make_unique<style::GeoJSONSource>("buildings", std::move(options));
    source->setGeoJSON(FeatureCollection{buildingOf(west), buildingOf(east)});
    return source;
}

// A map that keeps drawing
struct ArrivalFixture {
    util::RunLoop loop;
    HeadlessFrontend frontend{size, 1};
    StubMapObserver observer;
    std::vector<int> drawCalls; // of each frame
    int totalDrawCalls = 0;
    MapAdapter map{frontend,
                   observer,
                   std::make_shared<StubFileSource>(ResourceOptions::Default(), ClientOptions()),
                   MapOptions().withMapMode(MapMode::Continuous).withSize(size)};
    style::Source* source;

    ArrivalFixture(double x, std::unique_ptr<style::Source> newSource)
        : source(newSource.get()) {
        observer.didFinishRenderingFrameCallback = [this](const MapObserver::RenderFrameStatus& status) {
            drawCalls.push_back(status.renderingStats->totalDrawCalls - totalDrawCalls);
            totalDrawCalls = status.renderingStats->totalDrawCalls;
        };
        map.setPrefetchZoomDelta(0);
        map.getStyle().loadJSON(R"({"version":8,
          "light":{"anchor":"map","position":[1.5,215,35],"intensity":0.3,"shadow-intensity":0.5,"cast-shadows":true},
          "sources":{},
          "layers":[{"id":"background","type":"background","paint":{"background-color":"#e8e4d8"}}]})");
        map.getStyle().addSource(std::move(newSource));
        // Heights of the west come from the data, so its layer needs other shaders than that of the east
        addLayer("west", R"(["get","height"])");
        addLayer("east", "120");
        look(x);
    }

    void addLayer(const std::string& side, const std::string& height) {
        style::conversion::Error error;
        auto layer = style::conversion::convertJSON<std::unique_ptr<style::Layer>>(
            R"({"id":")" + side + R"(","type":"fill-extrusion","source":"buildings","filter":["==",["get","side"],")" +
                side + R"("],"paint":{"fill-extrusion-color":"#e0b890","fill-extrusion-height":)" + height + "}}",
            error);
        ASSERT_TRUE(layer) << error.message;
        map.getStyle().addLayer(std::move(*layer));
    }

    // Puts the camera `x` picture points east of the meridian 0 and draws until the map is at rest.
    void look(double x) {
        map.jumpTo(CameraOptions().withCenter(LatLng{300 * degreesPerPixel, x * degreesPerPixel}).withZoom(zoom));
        settle();
    }

    void arrive(const CanonicalTileID& tile) {
        source->as<style::CustomGeometrySource>()->setTileData(tile, FeatureCollection{buildingOf(tile)});
        settle();
    }

    // Draws until no frame has come for a while, which is also long enough for a shader that still compiles.
    void settle() {
        using namespace std::chrono;
        auto frames = drawCalls.size();
        const auto start = steady_clock::now();
        auto last = start;
        while (steady_clock::now() - last < milliseconds(400)) {
            loop.runOnce();
            std::this_thread::sleep_for(milliseconds(1));
            if (drawCalls.size() != frames) {
                frames = drawCalls.size();
                last = steady_clock::now();
            }
            ASSERT_LT(steady_clock::now() - start, seconds(20)) << "the map does not stop drawing";
        }
    }

    PremultipliedImage image() {
        gfx::BackendScope guard{*frontend.getBackend()};
        return frontend.readStillImage();
    }
};

int differentPixels(const PremultipliedImage& a, const PremultipliedImage& b) {
    int count = 0;
    for (size_t i = 0; i < a.bytes(); i += 4) {
        for (size_t channel = 0; channel < 4; ++channel) {
            if (std::abs(a.data[i + channel] - b.data[i + channel]) > 3) {
                ++count;
                break;
            }
        }
    }
    return count;
}

// The edge of a shadow may move by a fraction of a point when the shadow map was drawn for another place.
constexpr int allowedPixels = 100;

// Looks far away and back, which always draws the shadow map again.
PremultipliedImage expectedImage() {
    ArrivalFixture fixture(-80, sourceWithAll());
    fixture.look(2000);
    fixture.look(-80);
    return fixture.image();
}

} // namespace

// The shaders of the first buildings may still compile in the background when the tiles arrive.
TEST(ShadowTileArrival, FirstTilesCastShadows) {
    const auto expected = expectedImage();
    EXPECT_LE(differentPixels(expected, ArrivalFixture(-80, sourceWithAll()).image()), allowedPixels);
}

// The same for a tile that arrives last and is the first one with a building of its layer.
TEST(ShadowTileArrival, LastTileCastsShadow) {
    const auto expected = expectedImage();

    ArrivalFixture late(-80, sourceOnDemand());
    late.arrive(east);
    ASSERT_GT(differentPixels(expected, late.image()), 10 * allowedPixels);
    late.arrive(west);
    EXPECT_LE(differentPixels(expected, late.image()), allowedPixels);
}

// Also the shadow map of these tiles stays in use while the camera moves.
TEST(ShadowTileArrival, CameraMoveKeepsShadowMap) {
    ArrivalFixture fixture(-80, sourceOnDemand());
    fixture.arrive(east);
    const auto before = fixture.drawCalls.size();
    fixture.arrive(west);
    ASSERT_GT(fixture.drawCalls.size(), before);
    // The frame with the new tile also draws the shadow map
    const int withShadowMap = *std::max_element(fixture.drawCalls.begin() + before, fixture.drawCalls.end());
    for (int step = 1; step <= 10; ++step) {
        const auto frames = fixture.drawCalls.size();
        fixture.look(-80 + 5 * step);
        ASSERT_GT(fixture.drawCalls.size(), frames);
        for (auto frame = frames; frame < fixture.drawCalls.size(); ++frame) {
            EXPECT_LT(fixture.drawCalls[frame], withShadowMap) << "step " << step;
        }
    }
}
