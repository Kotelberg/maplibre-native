#include <mln/vulkan/pipeline_cache.hpp>

#include <mln/actor/scheduler.hpp>
#include <mln/util/file_cache.hpp>
#include <mln/util/filesystem.hpp>
#include <mln/util/instrumentation.hpp>
#include <mln/util/logging.hpp>
#include <mln/util/thread.hpp>
#include <mln/util/timer.hpp>
#include <mln/util/version.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <future>
#include <iomanip>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <system_error>
#include <utility>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace mln {
namespace vulkan {

namespace {

constexpr const char* fileName = "pipelines";
constexpr uint32_t maximumDeadStarts = 2;

// A driver can keep every pipeline it has ever seen, also those of older shaders. Beyond this size the next start
// begins with an empty cache.
constexpr std::size_t maximumSize = 16 * 1024 * 1024;

std::string keyText(const vk::PhysicalDeviceProperties& properties) {
    std::ostringstream content;
    content << "pipelines " << properties.vendorID << ' ' << properties.deviceID << ' ' << properties.driverVersion
            << ' ' << sizeof(void*) << ' ';
    for (const uint8_t byte : properties.pipelineCacheUUID) content << static_cast<int>(byte) << ' ';
    return content.str();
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

/// The file that a map keeps locked while it uses the saved pipelines, so that only one map does. It also holds the
/// mark, which makes setting that one small write to an open file. When a process ends, however that happens, the
/// system takes the lock away and leaves the mark.
class Mark {
public:
    enum Reason : uint32_t {
        /// The driver makes a pipeline
        Call = 1,
        /// Too few frames were drawn since the last pipeline
        Frames = 2,
        /// The driver reads or writes the data
        Data = 4
    };

    /// Null if another map has the file, in this process or another one, and where files cannot be locked.
    static std::shared_ptr<Mark> lock(const std::string& folder, const util::FileCache::Key& key) {
#ifdef _WIN32
        return nullptr;
#else
        std::error_code error;
        std::filesystem::create_directories(util::pathFromUTF8(folder), error);
        // Not named like the other files, which are deleted when there are too many
        const int descriptor = open((folder + "/pipelines.lock").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
        if (descriptor < 0) return nullptr;
        File file(flock(descriptor, LOCK_EX | LOCK_NB) == 0 ? fdopen(descriptor, "r+b") : nullptr, &std::fclose);
        if (!file) {
            close(descriptor);
            return nullptr;
        }
        return std::make_shared<Mark>(std::move(file), key);
#endif
    }

    using File = std::unique_ptr<std::FILE, int (*)(std::FILE*)>;
    Mark(File file_, const util::FileCache::Key& key_)
        : file(std::move(file_)),
          key(key_) {
        std::setvbuf(file.get(), nullptr, _IONBF, 0);
        Content content;
        if (std::fread(&content, sizeof(content), 1, file.get()) != 1) return;
        if (content.key == key) deadStarts = content.deadStarts;
        foundSet = content.set != 0;
        if (foundSet) ++deadStarts;
    }

    /// Whether the last process that used the saved pipelines ended with the mark. `forget` has to be called when they
    /// are deleted, or the next start counts the same end again.
    bool wasSet() const { return foundSet; }
    void forget() { write(false); }
    uint32_t getDeadStarts() const { return deadStarts; }

    /// Returns false if it could not be written. The driver must not use the data then.
    bool set(uint32_t added) {
        std::scoped_lock lock(mutex);
        if (reasons == 0 && !write(true)) return false;
        reasons |= added;
        if (added & Frames) frames = 0;
        return true;
    }

    void clear(uint32_t removed) {
        std::scoped_lock lock(mutex);
        remove(removed);
    }

    void frameSubmitted() {
        std::scoped_lock lock(mutex);
        if (++frames == framesUntilTrusted) remove(Frames);
    }

    /// The last pipeline was made some seconds ago. If a frame was drawn with it, the map may just be at rest.
    void rest() {
        std::scoped_lock lock(mutex);
        if (frames > 0 && !(reasons & Call)) remove(Frames);
    }

private:
    struct Content {
        util::FileCache::Key key{};
        uint32_t deadStarts = 0;
        uint32_t set = 0;
    };
    static_assert(sizeof(Content) == 24, "It is written as it is in memory");

    void remove(uint32_t removed) {
        if (!(reasons & removed)) return;
        // The driver has shown that it can work with the data
        if (reasons & removed & Frames) deadStarts = 0;
        reasons &= ~removed;
        if (reasons == 0) write(false);
    }

    bool write(bool set) {
        const Content content{.key = key, .deadStarts = deadStarts, .set = set ? 1u : 0u};
        std::rewind(file.get());
        return std::fwrite(&content, sizeof(content), 1, file.get()) == 1;
    }

    static constexpr int framesUntilTrusted = PipelineCache::framesUntilTrusted;

    const File file;
    const util::FileCache::Key key;
    bool foundSet = false;

    std::mutex mutex;
    uint32_t deadStarts = 0;
    uint32_t reasons = 0;
    int frames = 0;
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
          key(util::FileCache::makeKey(keyText(properties))),
          ready(loaded.get_future().share()),
          // Without a lower priority, because the render thread can be waiting for the file
          thread(std::make_unique<util::Thread<Worker>>(std::function<void()>{}, "PipelineCache", this, saveDelay)) {}

    ~Impl() {
        thread.reset();
        if (!mark) return;
        if (created != saved) {
            // The map was closed soon after it made a pipeline. Only the copy is made here, the file is written later,
            // and stays locked until then.
            if (auto data = unsavedData()) {
                Scheduler::GetBackground()->schedule(
                    [files_ = files, key_ = key, mark_ = mark, data_ = std::move(*data)] {
                        files_->save(fileName, key_, data_);
                    });
            }
        }
        cache.reset();
        mark->clear(Mark::Call | Mark::Frames);
    }

    vk::PipelineCache get() {
        const auto result = ready.get();
        if (!usesSavedData) return result;
        marked = mark->set(Mark::Call | Mark::Frames);
        return marked ? result : nullptr;
    }

    void pipelineCreated(Duration took) {
        if (marked) mark->clear(Mark::Call);
        ++created;
        creationTime += took.count();
        thread->actor().invoke(&Worker::pipelineCreated);
    }

    void frameSubmitted() {
        if (marked) mark->frameSubmitted();
    }

private:
    class Worker {
    public:
        Worker(Impl* impl_, Duration saveDelay_)
            : impl(*impl_),
              saveDelay(saveDelay_) {
            impl.load();
        }

        void pipelineCreated() {
            const auto now = Clock::now();
            if (!deadline) deadline = now + 5 * saveDelay;
            timer.start(std::clamp<Duration>(*deadline - now, Duration::zero(), saveDelay), Duration::zero(), [this] {
                deadline.reset();
                impl.save();
                if (impl.usesSavedData) impl.mark->rest();
            });
        }

    private:
        Impl& impl;
        const Duration saveDelay;
        util::Timer timer;
        std::optional<TimePoint> deadline;
    };

    void load() {
        MLN_TRACE_FUNC();
        const auto start = Clock::now();

        mark = Mark::lock(files->getFolder(), util::FileCache::makeKey(keyText(properties) + version::revision));
        if (!mark) {
            cache = create({});
            loaded.set_value(cache.get());
            log("starts empty and is not saved, because another map uses the file or it cannot be locked");
            return;
        }
        if (mark->wasSet()) {
            files->remove(fileName);
            mark->forget();
            log("a start ended while the driver used the saved data, which is deleted now (",
                mark->getDeadStarts(),
                " of ",
                maximumDeadStarts,
                ")");
        }
        if (mark->getDeadStarts() >= maximumDeadStarts) {
            log("off for this version of the driver and the engine");
            loaded.set_value(nullptr);
            return;
        }

        auto data = files->load(fileName, key);
        if (data && !isUsable(properties, *data)) data.reset();
        if (data && !mark->set(Mark::Data)) data.reset();
        if (data) {
            cache = create(*data);
            mark->clear(Mark::Data);
            if (!cache) data.reset();
        }
        usesSavedData = data.has_value();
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
        // The driver could also crash when it is asked for its data
        if (!mark || !cache || !mark->set(Mark::Data)) return std::nullopt;
        std::string result;
        try {
            const auto data = device.getPipelineCacheData(cache.get(), dispatcher);
            result.assign(reinterpret_cast<const char*>(data.data()), data.size());
        } catch (...) {
            Log::Warning(Event::Render, "Vulkan pipeline cache was not read");
        }
        mark->clear(Mark::Data);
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
        const auto data = unsavedData();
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

    // Set by the thread before `ready`
    std::shared_ptr<Mark> mark;
    bool usesSavedData = false;
    // Only used by the render thread
    bool marked = false;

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
