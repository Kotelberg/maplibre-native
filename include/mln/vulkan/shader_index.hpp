#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <set>
#include <string>

namespace mln {

namespace util {
class FileCache;
} // namespace util

namespace vulkan {

/// Remembers which compiled shaders maps have needed so far, in a file next to them. So a map can tell early if it
/// will have to compile something. It is only a hint: a map can need a shader that no map before it did.
class ShaderIndex {
public:
    /// @param key Another one when all shaders get new names
    ShaderIndex(std::shared_ptr<util::FileCache>, const std::array<uint64_t, 2>& key);

    /// Whether the folder has all shaders of the maps before this one
    bool isComplete() const { return complete; }

    /// Can be called from any thread.
    bool contains(const std::string& name) const;
    void add(const std::string& name);

private:
    const std::shared_ptr<util::FileCache> files;
    const std::array<uint64_t, 2> key;
    mutable std::mutex mutex;
    std::mutex writeMutex;
    std::set<std::string> names;
    bool complete = false;
};

} // namespace vulkan
} // namespace mln
