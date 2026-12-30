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
///
/// A driver can crash on data that is whole and its own. So a mark is in the folder while the driver works with saved
/// data: from before each pipeline until some frames were drawn after it. If a start finds the mark, the process before
/// has ended in between. It deletes the data and begins without. After two such starts, and none in between that went
/// well with saved data, nothing is saved any more for this version of the driver and of the engine.
///
/// Only one map at a time uses the file. Others work with an empty cache of their own, which is not saved.
class PipelineCache {
public:
    /// @param saveDelay The wait after the last new pipeline. While new ones keep coming, it is up to five times
    /// longer. If a map draws only a few frames after its last pipeline, the mark is there as long.
    PipelineCache(const RendererBackend&, std::shared_ptr<util::FileCache>, Duration saveDelay = Seconds(3));
    ~PipelineCache();

    /// Has to be called right before a pipeline is made. Waits until the file is read. Null if there is no cache to
    /// use, which is fine for making pipelines.
    vk::PipelineCache get();

    /// Has to be called right after that.
    void pipelineCreated(Duration took);

    /// Has to be called after a frame was given to the driver.
    void frameSubmitted();

    /// Whether the data was made by this device and this driver. Drivers have to check that too, but not all do.
    static bool isUsable(const vk::PhysicalDeviceProperties&, std::string_view data);

    /// So many frames after the last pipeline the mark is taken away.
    static constexpr int framesUntilTrusted = 10;

private:
    class Impl;
    const std::unique_ptr<Impl> impl;
};

} // namespace vulkan
} // namespace mln
