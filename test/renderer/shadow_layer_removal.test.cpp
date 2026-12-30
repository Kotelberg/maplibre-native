#include <mln/test/util.hpp>
#include <mln/test/stub_file_source.hpp>
#include <mln/test/map_adapter.hpp>

#include <mln/gfx/headless_frontend.hpp>
#include <mln/map/camera.hpp>
#include <mln/map/map_options.hpp>
#include <mln/style/conversion/json.hpp>
#include <mln/style/conversion/layer.hpp>
#include <mln/style/layer.hpp>
#include <mln/style/style.hpp>
#include <mln/util/image.hpp>
#include <mln/util/run_loop.hpp>

#include <cstdlib>
#include <memory>
#include <string>

using namespace mln;

namespace {

constexpr double shadowZoom = 15.5;
constexpr double noShadowZoom = 14.2;

std::string building(
    int height, const std::string& west, const std::string& south, const std::string& east, const std::string& north) {
    const auto at = [](const std::string& x, const std::string& y) {
        return "[" + x + "," + y + "]";
    };
    return R"({"type":"Feature","properties":{"height":)" + std::to_string(height) +
           R"(},"geometry":{"type":"Polygon","coordinates":[[)" + at(west, south) + "," + at(east, south) + "," +
           at(east, north) + "," + at(west, north) + "," + at(west, south) + "]]}}";
}

// Buildings below 80 m belong to the layer "low", the one of 80 m to every other layer.
struct ShadowMapFixture {
    util::RunLoop loop;
    HeadlessFrontend frontend{{256, 256}, 1};
    MapAdapter map{frontend,
                   MapObserver::nullObserver(),
                   std::make_shared<StubFileSource>(ResourceOptions::Default(), ClientOptions()),
                   MapOptions().withMapMode(MapMode::Static).withSize(frontend.getSize())};

    ShadowMapFixture() {
        map.getStyle().loadJSON(R"({"version":8,
          "light":{"anchor":"map","position":[1.5,215,35],"intensity":0.3,"shadow-intensity":0.5,
                   "cast-shadows":["step",["zoom"],false,14.5,true]},
          "sources":{"buildings":{"type":"geojson","data":{"type":"FeatureCollection","features":[)" +
                                building(60, "-0.0015", "-0.0006", "-0.0006", "0.0006") + "," +
                                building(45, "-0.0001", "-0.0015", "0.0011", "-0.0008") + "," +
                                building(80, "0.0002", "0.0002", "0.0013", "0.0013") + R"(]}}},
          "layers":[{"id":"background","type":"background","paint":{"background-color":"#e8e4d8"}}]})");
        show(shadowZoom);
    }

    void addLayer(const std::string& id) {
        style::conversion::Error error;
        auto layer = style::conversion::convertJSON<std::unique_ptr<style::Layer>>(
            R"({"id":")" + id + R"(","type":"fill-extrusion","source":"buildings","filter":[")" +
                (id == "low" ? "<" : "==") + R"(",["get","height"],80],
                "paint":{"fill-extrusion-color":"#e0b890","fill-extrusion-height":["get","height"]}})",
            error);
        ASSERT_TRUE(layer) << error.message;
        map.getStyle().addLayer(std::move(*layer));
    }

    HeadlessFrontend::RenderResult show(double zoom, LatLng center = {0, 0}) {
        map.jumpTo(CameraOptions().withCenter(center).withZoom(zoom).withPitch(40.0));
        return frontend.render(map);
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

PremultipliedImage onlyLayer(const std::string& id) {
    ShadowMapFixture fixture;
    fixture.addLayer(id);
    (void)fixture.show(shadowZoom);
    return fixture.show(shadowZoom).image;
}

constexpr int allowedPixels = 256 * 256 / 2000;

} // namespace

// The shadow map is kept between frames, so removing a layer has to draw it again.
TEST(ShadowLayerRemoval, RemovedLayerCastsNoShadow) {
    for (const auto& [removed, kept] : {std::pair{"high", "low"}, std::pair{"low", "high"}}) {
        ShadowMapFixture fixture;
        fixture.addLayer("low");
        fixture.addLayer("high");
        (void)fixture.show(shadowZoom);
        const auto both = fixture.show(shadowZoom).image;
        const auto expected = onlyLayer(kept);
        ASSERT_GT(differentPixels(expected, both), allowedPixels);

        fixture.map.getStyle().removeLayer(removed);
        EXPECT_LE(differentPixels(expected, fixture.show(shadowZoom).image), allowedPixels) << "without " << removed;
    }
}

// A layer that is removed while shadows are off must not cast one when they turn on again.
TEST(ShadowLayerRemoval, LayerRemovedWithoutShadowsCastsNone) {
    for (const auto& [removed, kept] : {std::pair{"high", "low"}, std::pair{"low", "high"}}) {
        ShadowMapFixture fixture;
        fixture.addLayer("low");
        fixture.addLayer("high");
        (void)fixture.show(shadowZoom);
        (void)fixture.show(shadowZoom);
        (void)fixture.show(noShadowZoom);

        fixture.map.getStyle().removeLayer(removed);
        (void)fixture.show(noShadowZoom);
        const auto expected = onlyLayer(kept);
        EXPECT_LE(differentPixels(expected, fixture.show(shadowZoom).image), allowedPixels) << "without " << removed;
        // Also after the shadow map was drawn again for another place
        (void)fixture.show(shadowZoom, {0.1, 0.1});
        EXPECT_LE(differentPixels(expected, fixture.show(shadowZoom).image), allowedPixels) << "without " << removed;
    }
}

// Layers that come and go, with shadows on or off when they go, leave nothing behind.
TEST(ShadowLayerRemoval, ManyLayersLeaveNothingBehind) {
    ShadowMapFixture fixture;
    fixture.addLayer("low");
    const auto addAndRemove = [&](int round) {
        const auto id = "high-" + std::to_string(round);
        fixture.addLayer(id);
        (void)fixture.show(shadowZoom);
        (void)fixture.show(shadowZoom);
        if (round % 2) (void)fixture.show(noShadowZoom);
        fixture.map.getStyle().removeLayer(id);
        gfx::RenderingStats stats;
        // Buffers are freed some frames after their last use
        for (int i = 0; i < 6; ++i) stats = fixture.show(shadowZoom).stats;
        return stats;
    };
    int round = 0;
    while (round < 4) (void)addAndRemove(round++);
    const auto before = addAndRemove(round++);
    while (round < 20) (void)addAndRemove(round++);
    const auto after = addAndRemove(round++);
    EXPECT_EQ(before.numBuffers, after.numBuffers);
    EXPECT_EQ(before.numUniformBuffers, after.numUniformBuffers);
    EXPECT_EQ(before.memBuffers, after.memBuffers);
}
