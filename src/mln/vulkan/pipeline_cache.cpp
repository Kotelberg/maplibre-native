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
#include <memory>
#include <iomanip>
#include <optional>
#include <sstream>
#include <string>
#include <utility>

namespace mln {
namespace vulkan {

namespace {

constexpr const char* fileName = "pipelines";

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
          ready(loaded.get_future().share()),
          // Without a lower priority, because the render thread can be waiting for the file
          thread(std::make_unique<util::Thread<Worker>>(std::function<void()>{}, "PipelineCache", this, saveDelay)) {}

    ~Impl() {
        thread.reset();
        if (created == saved) return;
        // The map was closed soon after it made a pipeline. Only the copy is made here, the file is written later.
        if (auto data = unsavedData()) {
            Scheduler::GetBackground()->schedule(
                [files_ = files, key_ = key, data_ = std::move(*data)] { files_->save(fileName, key_, data_); });
        }
    }

    vk::PipelineCache get() const { return ready.get(); }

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
        std::optional<TimePoint> deadline;
    };

    void load() {
        MLN_TRACE_FUNC();
        const auto start = Clock::now();

        auto data = files->load(fileName, key);
        if (data && !isUsable(properties, *data)) data.reset();
        if (data) {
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

vk::PipelineCache PipelineCache::get() const {
    return impl->get();
}

void PipelineCache::pipelineCreated(Duration took) {
    impl->pipelineCreated(took);
}

} // namespace vulkan
} // namespace mln
