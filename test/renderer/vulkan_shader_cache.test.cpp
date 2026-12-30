#if MLN_RENDER_BACKEND_VULKAN
#include <mln/test/util.hpp>
#include <mln/test/map_adapter.hpp>
#include <mln/test/stub_file_source.hpp>

#include <mln/actor/scheduler.hpp>
#include <mln/gfx/headless_frontend.hpp>
#include <mln/map/camera.hpp>
#include <mln/map/map_options.hpp>
#include <mln/style/style.hpp>
#include <mln/util/image.hpp>
#include <mln/util/file_cache.hpp>
#include <mln/util/io.hpp>
#include <mln/util/run_loop.hpp>
#include <mln/vulkan/pipeline_cache.hpp>
#include <mln/vulkan/renderer_backend.hpp>
#include <mln/vulkan/shader_index.hpp>

#include <cstddef>
#include <cstring>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace mln;
namespace fs = std::filesystem;

namespace {

constexpr const char* style = R"STYLE({
  "version": 8,
  "light": {"anchor": "map", "position": [1.5, 215, 35], "cast-shadows": true, "shadow-intensity": 0.5},
  "sources": {"area": {"type": "geojson", "data": {"type": "Feature", "properties": {"height": 60}, "geometry": {
    "type": "Polygon",
    "coordinates": [[[-0.001, -0.001], [0.001, -0.001], [0.001, 0.0005], [-0.001, 0.0005], [-0.001, -0.001]]]}}}},
  "layers": [
    {"id": "background", "type": "background", "paint": {"background-color": "#e8e4d8"}},
    {"id": "fill", "type": "fill", "source": "area", "paint": {"fill-color": "#88aa88"}},
    {"id": "line", "type": "line", "source": "area", "paint": {"line-color": "#aa2222", "line-width": 12}},
    {"id": "building", "type": "fill-extrusion", "source": "area",
     "paint": {"fill-extrusion-color": "#e0b890", "fill-extrusion-height": ["get", "height"]}}
  ]
})STYLE";

struct Drawing {
    PremultipliedImage image;
    std::size_t compiled = 0;
    std::size_t read = 0;
    /// Whether the cache looked complete before the map was drawn
    bool complete = false;
};

Drawing draw(const std::string& folder) {
    // Not the default loop, which all threads share
    util::RunLoop loop{util::RunLoop::Type::New};
    HeadlessFrontend frontend{{128, 128}, 1};
    auto& backend = static_cast<vulkan::RendererBackend&>(*frontend.getBackend());
    backend.setShaderCachePath(folder);
    MapAdapter map(frontend,
                   MapObserver::nullObserver(),
                   std::make_shared<StubFileSource>(ResourceOptions::Default(), ClientOptions()),
                   MapOptions().withMapMode(MapMode::Static).withSize(frontend.getSize()));
    map.getStyle().loadJSON(style);
    map.jumpTo(CameraOptions().withCenter(LatLng{0, 0}).withZoom(15.5).withPitch(40.0));
    Drawing drawing;
    if (const auto& index = backend.getShaderIndex()) drawing.complete = index->isComplete();
    drawing.image = frontend.render(map).image;
    if (const auto& cache = backend.getShaderCache()) {
        drawing.compiled = cache->misses();
        drawing.read = cache->hits();
    }
    return drawing;
}

void waitForFiles() {
    Scheduler::GetBackground()->waitForEmpty();
}

class VulkanShaderCache : public ::testing::Test {
protected:
    const std::string folder = (fs::temp_directory_path() / "mln-shader-cache-test" /
                                ::testing::UnitTest::GetInstance()->current_test_info()->name())
                                   .string();
    const std::string pipelines = folder + "/pipelines.cache";
    const std::string lock = folder + "/pipelines.lock";
    const std::string index = folder + "/shaders.cache";
    // Keeps the pool, and with it the tasks that write files, between two maps
    const std::shared_ptr<Scheduler> background = Scheduler::GetBackground();
    const PremultipliedImage expected = draw({}).image;

    void SetUp() override { fs::remove_all(folder); }
    void TearDown() override { fs::remove_all(folder); }

    void expectRightPicture(const Drawing& drawing) const {
        ASSERT_EQ(expected.bytes(), drawing.image.bytes());
        EXPECT_EQ(0, std::memcmp(expected.data.get(), drawing.image.data.get(), expected.bytes()));
    }

    Drawing drawAndCheck() const {
        auto drawing = draw(folder);
        waitForFiles();
        expectRightPicture(drawing);
        return drawing;
    }

    /// The files with shaders. What the driver writes for its pipelines need not be the same each time.
    std::map<std::string, std::string> files() const {
        std::map<std::string, std::string> result;
        for (const auto& entry : fs::directory_iterator(folder)) {
            if (entry.path() == pipelines || entry.path() == lock || entry.path() == index) continue;
            result[entry.path().string()] = util::read_file(entry.path().string());
        }
        return result;
    }
};

} // namespace

TEST_F(VulkanShaderCache, TheNextMapCompilesNothing) {
    const auto first = drawAndCheck();
    EXPECT_GT(first.compiled, 5u);
    EXPECT_EQ(0u, first.read);
    const auto written = files();
    EXPECT_GE(written.size(), first.compiled);

    const auto second = drawAndCheck();
    EXPECT_EQ(0u, second.compiled);
    EXPECT_EQ(first.compiled, second.read);
    EXPECT_EQ(written, files());
}

// A file that is not what was saved leads to a normal compile and is replaced.
TEST_F(VulkanShaderCache, UnusableFilesAreReplaced) {
    const auto first = drawAndCheck();
    ASSERT_GT(first.compiled, 5u);
    const auto good = files();

    using Damage = std::function<std::string(const std::string&)>;
    const std::vector<std::pair<const char*, Damage>> damages = {
        {"empty",
         [](const std::string&) {
             return std::string();
         }},
        {"cut off",
         [](const std::string& data) {
             return data.substr(0, data.size() / 2);
         }},
        {"foreign",
         [](const std::string&) {
             return std::string("not a shader");
         }},
        {"changed",
         [](std::string data) {
             data[data.size() / 2] ^= 1;
             return data;
         }},
        {"another shader",
         [&](const std::string& data) {
             // Whole and valid, but not the shader that belongs under this name
             return data == good.begin()->second ? good.rbegin()->second : good.begin()->second;
         }},
    };
    for (const auto& [name, damage] : damages) {
        SCOPED_TRACE(name);
        for (const auto& [path, data] : good) util::write_file(path, damage(data));
        const auto next = drawAndCheck();
        EXPECT_EQ(first.compiled, next.compiled);
        EXPECT_EQ(0u, next.read);
        EXPECT_EQ(good, files());
    }
}

// The compiler is prepared ahead only if this says that the map will need it.
TEST_F(VulkanShaderCache, TellsIfAShaderIsMissing) {
    EXPECT_FALSE(drawAndCheck().complete);
    EXPECT_TRUE(drawAndCheck().complete);

    fs::remove(files().begin()->first);
    EXPECT_FALSE(drawAndCheck().complete);
    EXPECT_TRUE(drawAndCheck().complete);

    // Without the list the shaders are still used, and the list is made again
    fs::remove(index);
    const auto drawing = drawAndCheck();
    EXPECT_FALSE(drawing.complete);
    EXPECT_EQ(0u, drawing.compiled);
    EXPECT_TRUE(drawAndCheck().complete);

    // A shader that no map needs any more must not count as missing for ever
    vulkan::ShaderIndex known(std::make_shared<util::FileCache>(folder, 1024 * 1024), util::FileCache::makeKey("list"));
    const auto name = fs::path(files().begin()->first).stem().string();
    known.add(name);
    known.add("gone");
    {
        vulkan::ShaderIndex next(std::make_shared<util::FileCache>(folder, 1024 * 1024),
                                 util::FileCache::makeKey("list"));
        EXPECT_FALSE(next.isComplete());
        next.add(name);
    }
    vulkan::ShaderIndex last(std::make_shared<util::FileCache>(folder, 1024 * 1024), util::FileCache::makeKey("list"));
    EXPECT_TRUE(last.isComplete());
}

// The same for the pipelines, also when the file is whole but the driver's data in it is from another device.
TEST_F(VulkanShaderCache, UnusablePipelinesAreReplaced) {
    drawAndCheck();
    const auto good = util::read_file(pipelines);

    // The key comes after the magic characters and the version in the header of a file, which has 48 bytes
    constexpr std::size_t headerSize = 48;
    ASSERT_GT(good.size(), headerSize + 32);
    util::FileCache::Key key;
    std::memcpy(key.data(), good.data() + 16, sizeof(key));
    util::FileCache cache(folder, 32 * 1024 * 1024);
    const auto properties = [] {
        util::RunLoop loop{util::RunLoop::Type::New};
        HeadlessFrontend frontend{{8, 8}, 1};
        return static_cast<vulkan::RendererBackend&>(*frontend.getBackend()).getDeviceProperties();
    }();
    const auto usable = [&] {
        const auto data = cache.load("pipelines", key);
        return data && vulkan::PipelineCache::isUsable(properties, *data);
    };
    EXPECT_TRUE(usable());

    const std::vector<std::pair<const char*, std::function<void()>>> damages = {
        {"cut off",
         [&] {
             util::write_file(pipelines, good.substr(0, good.size() / 2));
         }},
        {"changed",
         [&] {
             auto data = good;
             data[data.size() / 2] ^= 1;
             util::write_file(pipelines, data);
         }},
        {"another device",
         [&] {
             auto data = good.substr(headerSize);
             data[8] ^= 1;
             ASSERT_TRUE(cache.save("pipelines", key, data));
         }},
    };
    for (const auto& [name, damage] : damages) {
        SCOPED_TRACE(name);
        damage();
        EXPECT_FALSE(usable());
        drawAndCheck();
        EXPECT_TRUE(usable());
    }
}

TEST_F(VulkanShaderCache, TwoMapsAtOnce) {
    for (const char* cache : {"empty", "filled"}) {
        SCOPED_TRACE(cache);
        std::vector<std::future<Drawing>> maps;
        for (int i = 0; i < 2; ++i) maps.push_back(std::async(std::launch::async, draw, folder));
        for (auto& map : maps) expectRightPicture(map.get());
        waitForFiles();
    }
    EXPECT_EQ(0u, drawAndCheck().compiled);
}

#endif
