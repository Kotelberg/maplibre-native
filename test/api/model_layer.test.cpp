#include <mln/test/stub_map_observer.hpp>
#include <mln/test/util.hpp>

#include <mln/gfx/backend_scope.hpp>
#include <mln/gfx/headless_frontend.hpp>
#include <mln/gfx/shader_group.hpp>
#include <mln/gfx/shader_registry.hpp>
#include <mln/map/map.hpp>
#include <mln/map/map_options.hpp>
#include <mln/storage/resource_options.hpp>
#include <mln/style/conversion/geojson.hpp>
#include <mln/style/expression/dsl.hpp>
#include <mln/style/layers/model_layer.hpp>
#include <mln/style/sources/geojson_source.hpp>
#include <mln/style/style.hpp>
#include <mln/util/io.hpp>
#include <mln/util/run_loop.hpp>
#include <mln/util/timer.hpp>

#include <cstdlib>
#include <functional>
#include <optional>
#include <string>

using namespace mln;
using namespace mln::style;

namespace {

// `ModelLayer::setModelAssets` is a runtime-only SDK registry, not a style
// JSON property (see include/mln/style/layers/model_layer.hpp -- it
// mirrors `Style::addImage`: the style references a model only by
// `model-id`, and the host registers the id -> local GLB path mapping at
// runtime). Consequently there is no "inject modelAssets via style JSON"
// path for a render-test harness to hook into -- and none is needed: this
// test builds the model layer straight through the same public C++ API a
// real embedder would call, exactly the way test/api/custom_geometry_source.test.cpp builds its
// source directly in C++ rather than via style JSON. That IS the resolution to the
// "how does a render test register a runtime-only asset" question: the test
// *is* the registration call, not a style-JSON workaround.
// `exerciseFootprint` is scoped to callers that actually reach the
// footprint-consuming baked-mesh path (render_model_layer.cpp only applies
// `model-footprint` to resolved-model instances -- the placeholder-cube
// fallback ignores it entirely), so PlaceholderCube's golden is unaffected
// either way; it's kept an opt-in parameter so that test stays exactly as
// it was before this property was covered.
void addDemoModelLayer(Map& map, const std::optional<std::string>& glbPath, bool exerciseFootprint = false) {
    style::conversion::Error error;
    auto geojson = style::conversion::parseGeoJSON(
        R"({"type":"FeatureCollection","features":[
{"type":"Feature","properties":{"bearing":0,"size":15,"footprint":0.4},"geometry":{"type":"Point","coordinates":[30.5224,50.4505]}},
{"type":"Feature","properties":{"bearing":45,"size":30,"footprint":1.6},"geometry":{"type":"Point","coordinates":[30.5234,50.4495]}},
{"type":"Feature","properties":{"bearing":120,"size":50,"footprint":0.7},"geometry":{"type":"Point","coordinates":[30.5246,50.4503]}}]})",
        error);
    ASSERT_TRUE(static_cast<bool>(geojson)) << error.message;

    auto source = std::make_unique<GeoJSONSource>("model-demo-points");
    source->setGeoJSON(*geojson);
    map.getStyle().addSource(std::move(source));

    namespace dsl = style::expression::dsl;
    auto layer = std::make_unique<ModelLayer>("model-demo", "model-demo-points");
    layer->setModelRotation(PropertyExpression<float>(dsl::number(dsl::get("bearing"))));
    layer->setModelScale(PropertyExpression<float>(dsl::number(dsl::get("size"))));
    if (exerciseFootprint) {
        // model-footprint: x/y scale independent of height (data-driven),
        // mirroring bin/render.cpp's --model-layer harness. Per-feature
        // values (0.4/1.6/0.7) so the property is genuinely covered, not
        // just left at its 1.0 default.
        layer->setModelFootprint(PropertyExpression<float>(dsl::number(dsl::get("footprint"))));
    }
    layer->setModelOpacity(0.9f);
    layer->setMinZoom(15.0f);
    if (glbPath) {
        layer->setModelAssets({{"demo", *glbPath}});
        layer->setModelId(std::string("demo"));
    }
    map.getStyle().addLayer(std::move(layer));
}

} // namespace

TEST(ModelLayer, PlaceholderCube) {
    util::RunLoop loop;
    // Force the render layer's viewport-cover build to happen on the very
    // first frame instead of debouncing across two frames -- see
    // MLN_MODEL_NO_DEBOUNCE in render_model_layer.cpp; without this, a
    // single frontend.render() call could observe stale (empty) drawables.
    setenv("MLN_MODEL_NO_DEBOUNCE", "1", 1);

    HeadlessFrontend frontend{1};
    Map map(frontend,
            MapObserver::nullObserver(),
            MapOptions().withMapMode(MapMode::Static).withSize(frontend.getSize()),
            ResourceOptions().withCachePath(":memory:").withAssetPath("test/fixtures/api/assets"));
    map.getStyle().loadJSON(util::read_file("test/fixtures/model_layer/style.json"));
    map.jumpTo(CameraOptions().withCenter(LatLng{50.4501, 30.5234}).withZoom(15.5).withBearing(20.0).withPitch(45.0));

    // No modelAssets registered at all: every feature's `model-id` ("demo")
    // fails to resolve, so all three fall back to the placeholder cube path.
    addDemoModelLayer(map, std::nullopt);

    test::checkImage("test/fixtures/model_layer/placeholder_cube", frontend.render(map).image, 0.0008, 0.1);
}

TEST(ModelLayer, GlbAsset) {
    util::RunLoop loop;
    setenv("MLN_MODEL_NO_DEBOUNCE", "1", 1);

    HeadlessFrontend frontend{1};
    Map map(frontend,
            MapObserver::nullObserver(),
            MapOptions().withMapMode(MapMode::Static).withSize(frontend.getSize()),
            ResourceOptions().withCachePath(":memory:").withAssetPath("test/fixtures/api/assets"));
    map.getStyle().loadJSON(util::read_file("test/fixtures/model_layer/style.json"));
    map.jumpTo(CameraOptions().withCenter(LatLng{50.4501, 30.5234}).withZoom(15.5).withBearing(20.0).withPitch(45.0));

    // The CC0 house.glb fixture (see test/fixtures/model_layer/generate_house_glb.py)
    // registered under id "demo" and selected via `model-id` -- exercises
    // the real glTF parse + bake path (glb_mesh_loader.cpp), not just the
    // placeholder. Also exercises `model-footprint` (data-driven, per
    // feature) since this is the only path that actually consumes it.
    addDemoModelLayer(map, std::string("test/fixtures/model_layer/house.glb"), /*exerciseFootprint=*/true);

    test::checkImage("test/fixtures/model_layer/glb_house", frontend.render(map).image, 0.0008, 0.1);
}

#if MLN_RENDER_BACKEND_METAL
namespace {

// A continuous map with one house, on which shaders compile asynchronously as they do in an app.
// Still images compile inline and cannot show a drawable that was skipped for a late shader.
class ContinuousHouse {
public:
    util::RunLoop loop;
    StubMapObserver observer;
    HeadlessFrontend frontend{1};
    Map map{frontend,
            observer,
            MapOptions().withMapMode(MapMode::Continuous).withSize(frontend.getSize()),
            ResourceOptions().withCachePath(":memory:").withAssetPath("test/fixtures/api/assets")};
    std::size_t frames = 0;
    std::size_t totalDraws = 0;
    std::size_t frameDraws = 0; // in the last frame, offscreen targets included
    bool idle = false;

    ContinuousHouse() {
        observer.didFinishRenderingFrameCallback = [this](MapObserver::RenderFrameStatus status) {
            ++frames;
            idle = false;
            const auto total = static_cast<std::size_t>(status.renderingStats->totalDrawCalls);
            frameDraws = total - totalDraws;
            totalDraws = total;
        };
        observer.didBecomeIdleCallback = [this] {
            idle = true;
        };
    }

    void load() {
        map.getStyle().loadJSON(util::read_file("test/fixtures/model_layer/style.json"));
        map.jumpTo(CameraOptions().withCenter(LatLng{50.4501, 30.5234}).withZoom(16.0).withPitch(45.0));
        // With a source before its own, a layer is switched off and on again in every frame.
        map.getStyle().addSource(std::make_unique<GeoJSONSource>("another"));
        map.getStyle().addSource(std::make_unique<GeoJSONSource>("house"));
        setSelected(false);

        namespace dsl = style::expression::dsl;
        auto layer = std::make_unique<ModelLayer>("house", "house");
        layer->setModelScale(PropertyExpression<float>(dsl::number(dsl::get("size"))));
        layer->setModelAssets({{"house", "test/fixtures/model_layer/house.glb"}});
        layer->setModelId(std::string("house"));
        map.getStyle().addLayer(std::move(layer));
    }

    void setData(const std::string& json) {
        style::conversion::Error error;
        const auto geojson = style::conversion::parseGeoJSON(json, error);
        ASSERT_TRUE(static_cast<bool>(geojson)) << error.message;
        static_cast<GeoJSONSource*>(map.getStyle().getSource("house"))->setGeoJSON(*geojson);
        idle = false;
    }

    // What a tap does in an app: the same feature again, with only `selected` changed.
    void setSelected(bool selected) {
        setData(std::string(R"({"type":"Feature","properties":{"size":50,"selected":)") +
                (selected ? "true" : "false") + R"(},"geometry":{"type":"Point","coordinates":[30.5234,50.4501]}})");
    }

    // Loads the house and selects it, until the glow is on screen.
    void loadSelected() {
        load();
        ASSERT_TRUE(runUntil([&] { return idle && drawnPixels() > 0; }));
        const auto unselected = goldPixels();
        setSelected(true);
        ASSERT_TRUE(runUntil([&] { return idle && goldPixels() > unselected; }));
    }

    // Draw calls of one more frame, once the map has nothing left to do.
    std::size_t idleFrameDraws() {
        EXPECT_TRUE(settles());
        idle = false;
        map.triggerRepaint();
        EXPECT_TRUE(settles());
        return frameDraws;
    }

    bool runUntil(const std::function<bool()>& condition, Duration timeout = Seconds(10)) {
        const auto deadline = Clock::now() + timeout;
        bool met = false;
        util::Timer poll;
        poll.start(Duration::zero(), Milliseconds(10), [&] {
            met = condition();
            if (met || Clock::now() > deadline) {
                poll.stop();
                loop.stop();
            }
        });
        loop.run();
        return met;
    }

    PremultipliedImage readImage() {
        gfx::BackendScope scope{*frontend.getBackend()};
        return frontend.readStillImage();
    }

    std::size_t countPixels(const std::function<bool(const uint8_t*)>& matches) {
        const auto image = readImage();
        std::size_t count = 0;
        for (std::size_t i = 0; i < image.bytes(); i += 4) {
            count += matches(image.data.get() + i);
        }
        return count;
    }

    // Anything drawn over the plain background of the style.
    std::size_t drawnPixels() {
        return countPixels([](const uint8_t* p) { return p[0] != 0xe8 || p[1] != 0xe6 || p[2] != 0xe2; });
    }

    // The glow tints the light background towards gold, which takes out the blue. The house has some
    // pixels like that itself, so compare with the count before the selection.
    std::size_t goldPixels() {
        return countPixels([](const uint8_t* p) { return p[0] > 220 && p[0] > p[2] + 40; });
    }

    // Idle, with no new frame for a while. A change can report idle once before most of its frames.
    bool settles() {
        auto seen = frames;
        auto since = Clock::now();
        return runUntil([&] {
            if (!idle || frames != seen) {
                seen = frames;
                since = Clock::now();
            }
            return Clock::now() - since > Milliseconds(200);
        });
    }
};

// Behaves like a shader that Metal rejected: the context keeps the failure and always returns null.
class FailedShaderGroup final : public gfx::ShaderGroup {
public:
    gfx::ShaderPtr getOrCreateShader(gfx::Context&, const StringIDSetsPair&, std::string_view) override {
        return nullptr;
    }
};

} // namespace

// The glow has a shader of its own, first requested when a model is selected. The map must draw
// again when that shader is ready, without waiting for another selection or camera move.
TEST(ModelLayer, FirstSelectionGlowsOnceItsShaderIsReady) {
    ContinuousHouse test;
    test.load();
    ASSERT_TRUE(test.runUntil([&] { return test.idle && test.drawnPixels() > 0; }));
    const auto unselected = test.goldPixels();

    test.setSelected(true);
    EXPECT_TRUE(test.runUntil([&] { return test.idle && test.goldPixels() > unselected; }));
    EXPECT_TRUE(test.settles());
}

TEST(ModelLayer, FailedGlowShaderLeavesTheMapIdle) {
    ContinuousHouse test;
    test.observer.onRegisterShadersCallback = [](gfx::ShaderRegistry& registry) {
        ASSERT_TRUE(registry.replaceShader(std::make_shared<FailedShaderGroup>(), "ModelBloomShader"));
    };
    test.load();
    ASSERT_TRUE(test.runUntil([&] { return test.idle && test.drawnPixels() > 0; }));

    test.setSelected(true);
    EXPECT_TRUE(test.settles());
    EXPECT_GT(test.drawnPixels(), 0u);
}

// An app empties the source when the camera leaves the last model, with that model still selected.
TEST(ModelLayer, GlowLeavesWithTheLastModel) {
    ContinuousHouse test;
    test.loadSelected();

    test.setData(R"({"type":"FeatureCollection","features":[]})");
    ASSERT_TRUE(test.settles());
    EXPECT_EQ(test.drawnPixels(), 0u);
}

// The glow draws the model into an offscreen target first. A layer that is not drawn must not
// leave that work behind.
TEST(ModelLayer, RemovedLayerTakesItsGlowTargetAlong) {
    ContinuousHouse test;
    test.loadSelected();
    const auto selectedDraws = test.idleFrameDraws();

    test.idle = false;
    auto layer = test.map.getStyle().removeLayer("house");
    EXPECT_LE(test.idleFrameDraws(), 1u); // the background

    test.idle = false;
    test.map.getStyle().addLayer(std::move(layer));
    EXPECT_EQ(test.idleFrameDraws(), selectedDraws);
}

TEST(ModelLayer, HiddenLayerPausesItsGlow) {
    ContinuousHouse test;
    test.loadSelected();
    const auto selectedDraws = test.idleFrameDraws();
    auto* layer = test.map.getStyle().getLayer("house");

    test.idle = false;
    layer->setVisibility(VisibilityType::None);
    EXPECT_LE(test.idleFrameDraws(), 1u); // the background
    EXPECT_EQ(test.drawnPixels(), 0u);

    test.idle = false;
    layer->setVisibility(VisibilityType::Visible);
    EXPECT_EQ(test.idleFrameDraws(), selectedDraws);
}
#endif // MLN_RENDER_BACKEND_METAL
