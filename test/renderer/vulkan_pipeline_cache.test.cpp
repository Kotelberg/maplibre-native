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

#ifndef _WIN32
#include <csignal>
#include <unistd.h>
#endif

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
    // Holds a key of 16 bytes, the number of dead starts and whether the mark is set
    const std::string lock = folder + "/pipelines.lock";
    const std::shared_ptr<util::FileCache> files = std::make_shared<util::FileCache>(folder, 1024 * 1024);
    // Keeps the pool, and with it the tasks that write files, after the end of a cache
    const std::shared_ptr<Scheduler> background = Scheduler::GetBackground();
    vulkan::HeadlessBackend backend{{32, 32}};

    void SetUp() override {
        GTEST_FLAG_SET(death_test_style, "threadsafe");
        inParent([&] { fs::remove_all(folder); });
    }
    void TearDown() override { fs::remove_all(folder); }

    /// Tests that end a process run again in that process, which must leave the folder as it is until then.
    template <typename Step>
    static void inParent(Step&& step) {
        if (!::testing::internal::InDeathTestChild()) step();
    }

    /// One start of the application that goes well and saves its pipelines. Returns if it could use a cache.
    bool start() {
        bool usable = false;
        {
            vulkan::PipelineCache cache(backend, files, 1h);
            usable = static_cast<bool>(cache.get());
            cache.pipelineCreated(1ms);
        }
        background->waitForEmpty();
        return usable;
    }

    bool marked() const {
        uint32_t set = 0;
        const auto content = fs::exists(lock) ? util::read_file(lock) : std::string();
        if (content.size() == 24) std::memcpy(&set, content.data() + 20, sizeof(set));
        return set != 0;
    }

    bool waitUntilUnmarked() const {
        for (int i = 0; i < 1000 && marked(); ++i) std::this_thread::sleep_for(5ms);
        return !marked();
    }

    /// What a map does with a pipeline and the frames after it
    static void makePipeline(vulkan::PipelineCache& cache, int frames) {
        cache.get();
        cache.pipelineCreated(1ms);
        for (int i = 0; i < frames; ++i) cache.frameSubmitted();
    }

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

#ifndef _WIN32
// What a driver does that crashes on its own data. The process is ended while the driver makes the first pipeline.
#define EXPECT_DEAD_START()                                  \
    EXPECT_EXIT(                                             \
        {                                                    \
            vulkan::PipelineCache cache(backend, files, 1h); \
            cache.get();                                     \
            kill(getpid(), SIGKILL);                         \
        },                                                   \
        ::testing::KilledBySignal(SIGKILL),                  \
        "")

TEST_F(VulkanPipelineCache, OneDeadStartCostsOneStart) {
    inParent([&] {
        EXPECT_TRUE(start());
        EXPECT_TRUE(fs::exists(file));
    });
    EXPECT_DEAD_START();
    inParent([&] {
        EXPECT_TRUE(fs::exists(file));
        EXPECT_TRUE(marked());
        {
            // The next one works without the data, and saves it again
            vulkan::PipelineCache cache(backend, files, 1h);
            EXPECT_TRUE(cache.get());
            EXPECT_FALSE(fs::exists(file));
            cache.pipelineCreated(1ms);
        }
        background->waitForEmpty();
        EXPECT_TRUE(fs::exists(file));

        // The one after that goes well with the data, which forgets the dead start
        vulkan::PipelineCache cache(backend, files, 1h);
        EXPECT_TRUE(cache.get());
        EXPECT_TRUE(fs::exists(file));
        cache.pipelineCreated(1ms);
        for (int i = 0; i < vulkan::PipelineCache::framesUntilTrusted; ++i) {
            EXPECT_TRUE(marked());
            cache.frameSubmitted();
        }
        EXPECT_FALSE(marked());
    });

    EXPECT_DEAD_START();
    inParent([&] {
        EXPECT_TRUE(start()) << "it is the first dead start again";
        EXPECT_TRUE(fs::exists(file));
    });
}

TEST_F(VulkanPipelineCache, TwoDeadStartsTurnItOff) {
    inParent([&] { EXPECT_TRUE(start()); });
    EXPECT_DEAD_START();
    // Goes well, but without saved data, so it does not show that the driver can work with it
    inParent([&] { EXPECT_TRUE(start()); });
    EXPECT_DEAD_START();
    inParent([&] {
        for (int i = 0; i < 3; ++i) {
            EXPECT_FALSE(start());
            EXPECT_FALSE(fs::exists(file));
        }

        // The dead starts of another version of the driver or the engine do not count
        auto content = util::read_file(lock);
        ASSERT_EQ(24u, content.size());
        content[0] ^= 1;
        util::write_file(lock, content);
        EXPECT_TRUE(start());
        EXPECT_TRUE(fs::exists(file));
    });
}

// Buildings can arrive long after the first frames, and their pipelines are the first use of that part of the data.
TEST_F(VulkanPipelineCache, LatePipelineIsADeadStartToo) {
    inParent([&] { EXPECT_TRUE(start()); });
    EXPECT_EXIT(
        {
            vulkan::PipelineCache cache(backend, files, 1h);
            makePipeline(cache, vulkan::PipelineCache::framesUntilTrusted);
            std::this_thread::sleep_for(200ms);
            cache.get();
            kill(getpid(), SIGKILL);
        },
        ::testing::KilledBySignal(SIGKILL),
        "");
    inParent([&] {
        EXPECT_TRUE(fs::exists(file));
        vulkan::PipelineCache cache(backend, files, 1h);
        EXPECT_TRUE(cache.get());
        EXPECT_FALSE(fs::exists(file)) << "the next start must not use the same data";
    });
}

// The map that is left when the first one closes does not have the data, so its end says nothing about it.
TEST_F(VulkanPipelineCache, EndAfterTheFirstOfTwoMapsClosed) {
    inParent([&] { EXPECT_TRUE(start()); });
    EXPECT_EXIT(
        {
            const auto otherFiles = std::make_shared<util::FileCache>(folder, 1024 * 1024);
            auto first = std::make_unique<vulkan::PipelineCache>(backend, files, 1h);
            first->get();
            vulkan::PipelineCache second(backend, otherFiles, 1h);
            second.get();
            first.reset();
            second.get();
            if (otherFiles->hits() > 0) _exit(1);
            kill(getpid(), SIGKILL);
        },
        ::testing::KilledBySignal(SIGKILL),
        "")
        << "the second map used the data without a mark";
    inParent([&] {
        EXPECT_FALSE(marked());
        EXPECT_TRUE(start());
        EXPECT_TRUE(fs::exists(file));
    });
}

// And the first one keeps its mark when another map closes.
TEST_F(VulkanPipelineCache, EndAfterTheSecondOfTwoMapsClosed) {
    inParent([&] { EXPECT_TRUE(start()); });
    EXPECT_EXIT(
        {
            vulkan::PipelineCache first(backend, files, 1h);
            first.get();
            makePipeline(*std::make_unique<vulkan::PipelineCache>(backend, files, 1h), 20);
            kill(getpid(), SIGKILL);
        },
        ::testing::KilledBySignal(SIGKILL),
        "");
    inParent([&] {
        vulkan::PipelineCache cache(backend, files, 1h);
        EXPECT_TRUE(cache.get());
        EXPECT_FALSE(fs::exists(file));
    });
}

TEST_F(VulkanPipelineCache, AnotherProcessIsNoDeadStart) {
    std::unique_ptr<vulkan::PipelineCache> first;
    inParent([&] {
        EXPECT_TRUE(start());
        first = std::make_unique<vulkan::PipelineCache>(backend, files, 1h);
        EXPECT_TRUE(first->get());
    });
    EXPECT_EXIT(
        {
            {
                vulkan::PipelineCache second(backend, files, 1h);
                makePipeline(second, 1);
            }
            background->waitForEmpty();
            _exit(files->hits() == 0 ? 0 : 1);
        },
        ::testing::ExitedWithCode(0),
        "");
    inParent([&] { EXPECT_TRUE(fs::exists(file)) << "the first process still uses it"; });
}
#endif

TEST_F(VulkanPipelineCache, ClosingTheMapIsNoDeadStart) {
    EXPECT_TRUE(start());
    for (int i = 0; i < 3; ++i) {
        {
            vulkan::PipelineCache cache(backend, files, 1h);
            EXPECT_TRUE(cache.get());
            EXPECT_TRUE(marked());
        }
        EXPECT_FALSE(marked());
        EXPECT_TRUE(fs::exists(file));
    }
}

// The system can end the application at any time, which must not count while the map is at rest.
TEST_F(VulkanPipelineCache, NoMarkWhileNothingHappens) {
    EXPECT_TRUE(start());
    vulkan::PipelineCache cache(backend, files, 50ms);
    EXPECT_TRUE(cache.get());
    EXPECT_TRUE(marked());
    cache.pipelineCreated(1ms);
    std::this_thread::sleep_for(300ms);
    EXPECT_TRUE(marked()) << "nothing was drawn with the pipeline yet";

    makePipeline(cache, 1);
    EXPECT_TRUE(waitUntilUnmarked());
}

// The driver can take longer for a pipeline than the wait after the one before.
TEST_F(VulkanPipelineCache, MarkStaysWhileAPipelineIsMade) {
    EXPECT_TRUE(start());
    vulkan::PipelineCache cache(backend, files, 50ms);
    makePipeline(cache, 1);
    EXPECT_TRUE(cache.get());
    std::this_thread::sleep_for(300ms);
    EXPECT_TRUE(marked());
}

// The driver must not get the data if its crash would leave no trace.
TEST_F(VulkanPipelineCache, NoCacheWithoutAMark) {
    EXPECT_TRUE(start());
    fs::remove(lock);
    fs::create_directory(lock);
    const auto time = fs::last_write_time(file);
    EXPECT_TRUE(start()) << "an empty one";
    EXPECT_EQ(0u, files->hits());
    EXPECT_EQ(time, fs::last_write_time(file));
}

TEST_F(VulkanPipelineCache, OneMapAtATimeUsesTheFile) {
    EXPECT_TRUE(start());
    const auto time = fs::last_write_time(file);
    vulkan::PipelineCache first(backend, files, 1h);
    EXPECT_TRUE(first.get());
    EXPECT_EQ(1u, files->hits());

    EXPECT_TRUE(start()) << "an empty one";
    EXPECT_EQ(1u, files->hits());
    EXPECT_EQ(time, fs::last_write_time(file));
    EXPECT_TRUE(marked()) << "it belongs to the first map";
}

#endif
