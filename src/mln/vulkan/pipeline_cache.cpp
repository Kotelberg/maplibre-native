#include <mln/vulkan/pipeline_cache.hpp>

#include <mln/actor/scheduler.hpp>
#include <mln/util/file_cache.hpp>
#include <mln/util/instrumentation.hpp>
#include <mln/util/logging.hpp>
#include <mln/util/thread.hpp>
#include <mln/util/timer.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <functional>
#include <future>
#include <iomanip>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <utility>

namespace mln {
namespace vulkan {

namespace {

constexpr const char* fileName = "pipelines";
constexpr const char* markName = "pipelines-in-use";
constexpr uint32_t maximumDeadStarts = 2;

// A driver can keep every pipeline it has ever seen, also those of older shaders. Beyond this size the next start
// begins with an empty cache.
constexpr std::size_t maximumSize = 16 * 1024 * 1024;

util::FileCache::Key makeKey(const vk::PhysicalDeviceProperties& properties) {
    std::ostringstream content;
    content << "pipelines " << properties.vendorID << ' ' << properties.deviceID << ' ' << properties.driverVersion
            << ' ' << sizeof(void*) << ' ';
    for (const uint8_t byte : properties.pipelineCacheUUID) content << static_cast<int>(byte) << ' ';
    return util::FileCache::makeKey(content.str());
}

double milliseconds(Duration duration) {
    return std::chrono::duration<double, std::milli>(duration).count();
}

template <typename... Args>
void log(const Args&... args) {
    std::ostringstream message;
    message << std::fixed << std::setprecision(1) << "Vulkan pipeline cache: ";
    (message << ... << args);
    Log::Info(Event::Render, message.str());
}

/// The mark that is in the folder while the driver works with saved data
class Mark {
public:
    Mark(util::FileCache& files_, const util::FileCache::Key& key_)
        : files(files_),
          key(key_) {}

    /// Counts the last start if it ended while it had a mark. Returns whether it did.
    bool countDeadStart() {
        std::scoped_lock lock(mutex);
        const auto content = read();
        deadStarts = content.deadStarts;
        if (!content.set || content.process == thisProcess()) return false;
        ++deadStarts;
        write(false);
        return true;
    }

    uint32_t getDeadStarts() const { return deadStarts; }
    bool isSet() const { return state != State::None; }

    /// Returns false if it could not be written. The driver must not get the data then.
    bool set() {
        std::scoped_lock lock(mutex);
        if (state != State::None) return true;
        const auto content = read();
        if (content.set && content.process == thisProcess()) {
            // Another map of this process has set it, and takes it away again
            state = State::Shared;
            return true;
        }
        if (!write(true)) return false;
        state = State::Own;
        return true;
    }

    /// @param good Whether the driver has shown that it can work with the data. That forgets the dead starts.
    void clear(bool good) {
        std::scoped_lock lock(mutex);
        if (good) deadStarts = 0;
        if (state == State::Own) {
            if (deadStarts == 0) {
                files.remove(markName);
            } else {
                write(false);
            }
        }
        state = State::None;
    }

private:
    enum class State {
        None,
        Own,
        Shared
    };

    struct Content {
        uint64_t process = 0;
        uint32_t deadStarts = 0;
        uint32_t set = 0;
    };

    // The system gives the number of an ended process to a new one, so that number does not tell them apart
    static uint64_t thisProcess() {
        static const uint64_t token = [] {
            std::random_device random;
            return (static_cast<uint64_t>(random()) << 32) | random();
        }();
        return token;
    }

    Content read() const {
        Content content;
        const auto data = files.load(markName, key);
        if (data && data->size() == sizeof(content)) std::memcpy(&content, data->data(), sizeof(content));
        return content;
    }

    bool write(bool set) const {
        const Content content{.process = thisProcess(), .deadStarts = deadStarts, .set = set ? 1u : 0u};
        return files.save(markName, key, {reinterpret_cast<const char*>(&content), sizeof(content)});
    }

    // Maps of the same process can be opened at the same time
    static inline std::mutex mutex;

    util::FileCache& files;
    const util::FileCache::Key key;
    std::atomic<uint32_t> deadStarts = 0;
    std::atomic<State> state = State::None;
};

} // namespace

bool PipelineCache::isUsable(const vk::PhysicalDeviceProperties& properties, const std::string_view data) {
    // VkPipelineCacheHeaderVersionOne
    struct Header {
        uint32_t size;
        uint32_t version;
        uint32_t vendorID;
        uint32_t deviceID;
        std::array<uint8_t, VK_UUID_SIZE> uuid;
    } header;
    static_assert(sizeof(header) == 32);

    if (data.size() < sizeof(header)) return false;
    std::memcpy(&header, data.data(), sizeof(header));
    return header.size >= sizeof(header) && header.size <= data.size() &&
           header.version == VK_PIPELINE_CACHE_HEADER_VERSION_ONE && header.vendorID == properties.vendorID &&
           header.deviceID == properties.deviceID &&
           std::equal(header.uuid.begin(), header.uuid.end(), properties.pipelineCacheUUID.begin());
}

class PipelineCache::Impl {
public:
    Impl(const RendererBackend& backend, std::shared_ptr<util::FileCache> files_, Duration saveDelay)
        : device(backend.getDevice().get()),
          dispatcher(backend.getDispatcher()),
          properties(backend.getDeviceProperties()),
          files(std::move(files_)),
          key(makeKey(properties)),
          mark(*files, key),
          ready(loaded.get_future().share()),
          // Without a lower priority, because the render thread can be waiting for the file
          thread(std::make_unique<util::Thread<Worker>>(std::function<void()>{}, "PipelineCache", this, saveDelay)) {}

    ~Impl() {
        thread.reset();
        // The process has not ended, so this was not a dead start
        if (mark.isSet()) mark.clear(created > 0);
        if (created == saved) return;
        // The map was closed soon after it made a pipeline. Only the copy is made here, the file is written later.
        if (auto data = unsavedData()) {
            Scheduler::GetBackground()->schedule(
                [files_ = files, key_ = key, data_ = std::move(*data)] { files_->save(fileName, key_, data_); });
        }
    }

    vk::PipelineCache get() {
        const auto result = ready.get();
        if (untrusted && !mark.isSet()) {
            // The mark was taken away, because the map made no pipeline for a while
            mark.set();
            thread->actor().invoke(&Worker::watchMark);
        }
        return result;
    }

    void frameSubmitted() {
        if (untrusted && created > 0 && ++frames == framesUntilTrusted) thread->actor().invoke(&Worker::clearMark);
    }

    void pipelineCreated(Duration took) {
        ++created;
        creationTime += took.count();
        thread->actor().invoke(&Worker::pipelineCreated);
    }

private:
    class Worker {
    public:
        Worker(Impl* impl_, Duration saveDelay_)
            : impl(*impl_),
              saveDelay(saveDelay_) {
            impl.load();
            if (impl.untrusted) watchMark();
        }

        void watchMark() {
            markTimer.start(2 * saveDelay, Duration::zero(), [this] { clearMark(); });
        }

        void clearMark() {
            markTimer.stop();
            const bool good = impl.created > 0;
            if (good) impl.untrusted = false;
            impl.mark.clear(good);
        }

        void pipelineCreated() {
            const auto now = Clock::now();
            if (!deadline) deadline = now + 5 * saveDelay;
            timer.start(std::clamp<Duration>(*deadline - now, Duration::zero(), saveDelay), Duration::zero(), [this] {
                deadline.reset();
                impl.save();
            });
        }

    private:
        Impl& impl;
        const Duration saveDelay;
        util::Timer timer;
        util::Timer markTimer;
        std::optional<TimePoint> deadline;
    };

    void load() {
        MLN_TRACE_FUNC();
        const auto start = Clock::now();

        if (mark.countDeadStart()) {
            files->remove(fileName);
            log("a start ended while the driver used the saved data, which is deleted now (",
                mark.getDeadStarts(),
                " of ",
                maximumDeadStarts,
                ")");
        }
        if (mark.getDeadStarts() >= maximumDeadStarts) {
            log("off for this version of the driver");
            loaded.set_value(nullptr);
            return;
        }

        auto data = files->load(fileName, key);
        if (data && !isUsable(properties, *data)) data.reset();
        if (data && !mark.set()) data.reset();
        if (data) {
            untrusted = true;
            cache = create(*data);
            if (!cache) data.reset();
        }
        if (!cache) cache = create({});
        if (data) savedContent = util::FileCache::makeKey(*data);
        loaded.set_value(cache.get());

        if (data) {
            log("read ", data->size() / 1024, " KB in ", milliseconds(Clock::now() - start), " ms");
        } else {
            log("starts empty");
        }
    }

    vk::UniquePipelineCache create(const std::string& data) const {
        try {
            return device.createPipelineCacheUnique(
                vk::PipelineCacheCreateInfo().setInitialDataSize(data.size()).setPInitialData(data.data()),
                nullptr,
                dispatcher);
        } catch (...) {
            Log::Warning(Event::Render, "Vulkan pipeline cache was not created");
            return {};
        }
    }

    /// The driver's data, unless the file already has it. The driver allows this while the render thread makes
    /// pipelines.
    std::optional<std::string> unsavedData() {
        if (!cache) return std::nullopt;
        std::string result;
        try {
            const auto data = device.getPipelineCacheData(cache.get(), dispatcher);
            result.assign(reinterpret_cast<const char*>(data.data()), data.size());
        } catch (...) {
            Log::Warning(Event::Render, "Vulkan pipeline cache was not read");
            return std::nullopt;
        }
        if (!isUsable(properties, result)) return std::nullopt;
        if (result.size() > maximumSize) {
            files->remove(fileName);
            return std::nullopt;
        }
        const auto content = util::FileCache::makeKey(result);
        if (savedContent == content) return std::nullopt;
        savedContent = content;
        return result;
    }

    void save() {
        MLN_TRACE_FUNC();
        saved = created.load();
        const auto start = Clock::now();
        // The driver could also crash when it is asked for its data
        const bool ownMark = cache && !mark.isSet();
        if (ownMark && !mark.set()) return;
        const auto data = unsavedData();
        if (ownMark) mark.clear(false);
        const bool written = data && files->save(fileName, key, *data);
        const auto end = Clock::now();

        std::ostringstream result;
        if (written) {
            result << "saved " << data->size() / 1024 << " KB";
        } else {
            result << "nothing to save";
        }
        log(saved.load(),
            " pipelines made in ",
            milliseconds(Duration(creationTime.load())),
            " ms since the map was opened, ",
            result.str(),
            " in ",
            milliseconds(end - start),
            " ms");
    }

    const vk::Device device;
    const DispatchLoaderDynamic& dispatcher;
    const vk::PhysicalDeviceProperties properties;
    const std::shared_ptr<util::FileCache> files;
    const util::FileCache::Key key;
    Mark mark;
    // Saved data is in use, and nothing has shown yet that the driver can work with it
    std::atomic<bool> untrusted = false;
    int frames = 0;

    vk::UniquePipelineCache cache;
    std::promise<vk::PipelineCache> loaded;
    const std::shared_future<vk::PipelineCache> ready;

    // What the file holds. Only used by the thread, and after its end.
    std::optional<util::FileCache::Key> savedContent;
    std::atomic<uint64_t> created = 0;
    std::atomic<uint64_t> saved = 0;
    std::atomic<Duration::rep> creationTime = 0;

    std::unique_ptr<util::Thread<Worker>> thread;
};

PipelineCache::PipelineCache(const RendererBackend& backend, std::shared_ptr<util::FileCache> files, Duration saveDelay)
    : impl(std::make_unique<Impl>(backend, std::move(files), saveDelay)) {}

PipelineCache::~PipelineCache() = default;

vk::PipelineCache PipelineCache::get() {
    return impl->get();
}

void PipelineCache::pipelineCreated(Duration took) {
    impl->pipelineCreated(took);
}

void PipelineCache::frameSubmitted() {
    impl->frameSubmitted();
}

} // namespace vulkan
} // namespace mln
