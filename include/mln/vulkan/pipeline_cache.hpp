#pragma once

#include <mln/util/chrono.hpp>
#include <mln/vulkan/renderer_backend.hpp>

#include <memory>
#include <string_view>

namespace mln {
namespace vulkan {

/// The driver's cache of compiled pipelines, kept in a file from one start of the application to the next.
///
/// A thread of its own reads the file, and writes it some seconds after the last new pipeline: there is no time for
/// that when the system ends the application. All methods are called from the render thread.
class PipelineCache {
public:
    /// @param saveDelay The wait after the last new pipeline. While new ones keep coming, it is up to five times
    /// longer.
    PipelineCache(const RendererBackend&, std::shared_ptr<util::FileCache>, Duration saveDelay = Seconds(3));
    ~PipelineCache();

    /// Waits until the file is read. Null if the driver could not make a cache, which is fine for making pipelines.
    vk::PipelineCache get() const;

    /// Has to be called after a pipeline was made with this cache.
    void pipelineCreated(Duration took);

    /// Whether the data was made by this device and this driver. Drivers have to check that too, but not all do.
    static bool isUsable(const vk::PhysicalDeviceProperties&, std::string_view data);

private:
    class Impl;
    const std::unique_ptr<Impl> impl;
};

} // namespace vulkan
} // namespace mln
