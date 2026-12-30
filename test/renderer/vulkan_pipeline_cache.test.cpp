#if MLN_RENDER_BACKEND_VULKAN
#include <mln/test/util.hpp>

#include <mln/actor/scheduler.hpp>
#include <mln/util/file_cache.hpp>
#include <mln/util/io.hpp>
#include <mln/vulkan/headless_backend.hpp>
#include <mln/vulkan/pipeline_cache.hpp>

#include <chrono>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <thread>

using namespace mln;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

namespace {

class VulkanPipelineCache : public ::testing::Test {
protected:
    const std::string folder = (fs::temp_directory_path() / "mln-pipeline-cache-test" /
                                ::testing::UnitTest::GetInstance()->current_test_info()->name())
                                   .string();
    const std::string file = folder + "/pipelines.cache";
    const std::shared_ptr<util::FileCache> files = std::make_shared<util::FileCache>(folder, 1024 * 1024);
    // Keeps the pool, and with it the tasks that write files, after the end of a cache
    const std::shared_ptr<Scheduler> background = Scheduler::GetBackground();
    vulkan::HeadlessBackend backend{{32, 32}};

    void SetUp() override { fs::remove_all(folder); }
    void TearDown() override { fs::remove_all(folder); }

    bool waitForFile() const {
        for (int i = 0; i < 1000 && !fs::exists(file); ++i) std::this_thread::sleep_for(5ms);
        return fs::exists(file);
    }

    /// What this driver's cache holds before the first pipeline
    std::string emptyData() const {
        const auto cache = backend.getDevice()->createPipelineCacheUnique({}, nullptr, backend.getDispatcher());
        const auto data = backend.getDevice()->getPipelineCacheData(cache.get(), backend.getDispatcher());
        return {data.begin(), data.end()};
    }
};

} // namespace

// Not every driver checks the header itself, and one that takes the pipelines of another can crash.
TEST_F(VulkanPipelineCache, TakesOnlyDataOfThisDeviceAndDriver) {
    const auto& properties = backend.getDeviceProperties();
    const auto good = emptyData();
    EXPECT_TRUE(vulkan::PipelineCache::isUsable(properties, good));
    EXPECT_FALSE(vulkan::PipelineCache::isUsable(properties, {}));
    EXPECT_FALSE(vulkan::PipelineCache::isUsable(properties, std::string_view(good).substr(0, 31)));

    for (const std::size_t position :
         {std::size_t(4), std::size_t(8), std::size_t(12), std::size_t(16), std::size_t(31)}) {
        auto other = good;
        other[position] ^= 1;
        EXPECT_FALSE(vulkan::PipelineCache::isUsable(properties, other)) << "changed at " << position;
    }
    auto tooLong = good;
    const auto size = static_cast<uint32_t>(good.size() + 1);
    std::memcpy(tooLong.data(), &size, sizeof(size));
    EXPECT_FALSE(vulkan::PipelineCache::isUsable(properties, tooLong));
}

// The system can end the application at any time, so the file must not wait for the map to be closed.
TEST_F(VulkanPipelineCache, SavesWhileTheMapIsOpen) {
    vulkan::PipelineCache cache(backend, files, 20ms);
    EXPECT_TRUE(cache.get());
    std::this_thread::sleep_for(100ms);
    EXPECT_FALSE(fs::exists(file)) << "there is nothing to save without a pipeline";

    cache.pipelineCreated(1ms);
    EXPECT_TRUE(waitForFile());
}

TEST_F(VulkanPipelineCache, WaitsUntilNoPipelineIsAdded) {
    vulkan::PipelineCache cache(backend, files, 400ms);
    for (int i = 0; i < 8; ++i) {
        cache.pipelineCreated(1ms);
        EXPECT_FALSE(fs::exists(file));
        std::this_thread::sleep_for(100ms);
    }
    EXPECT_TRUE(waitForFile());
}

TEST_F(VulkanPipelineCache, DoesNotWaitForeverForThat) {
    vulkan::PipelineCache cache(backend, files, 200ms);
    for (int i = 0; i < 100 && !fs::exists(file); ++i) {
        cache.pipelineCreated(1ms);
        std::this_thread::sleep_for(50ms);
    }
    EXPECT_TRUE(fs::exists(file));
}

TEST_F(VulkanPipelineCache, SavesWhenTheMapIsClosedEarly) {
    std::make_unique<vulkan::PipelineCache>(backend, files, 1h)->pipelineCreated(1ms);
    background->waitForEmpty();
    EXPECT_TRUE(fs::exists(file));
}

TEST_F(VulkanPipelineCache, WritesOnlyWhatIsNew) {
    vulkan::PipelineCache(backend, files, 1h).pipelineCreated(1ms);
    background->waitForEmpty();
    ASSERT_TRUE(fs::exists(file));
    const auto time = fs::file_time_type::clock::now() - std::chrono::hours(1);
    fs::last_write_time(file, time);

    // No pipeline was added to what the file holds
    vulkan::PipelineCache(backend, files, 1h).pipelineCreated(1ms);
    background->waitForEmpty();
    EXPECT_TRUE(fs::last_write_time(file) - time < 1min);
}

#endif
