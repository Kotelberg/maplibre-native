#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace mln {
namespace util {

/// A folder of files that can be made again at any time, such as compiled shaders.
///
/// A file is only returned if it is complete, unchanged and belongs to the key. Otherwise it counts as missing. It
/// is written under another name and then renamed, so that a reader, another process or a sudden end of this one
/// never sees half of it. Problems with the disk never throw. All methods can be called from any thread.
class FileCache {
public:
    using Key = std::array<uint64_t, 2>;

    /// The key of everything a file depends on. It tells versions apart, but does not protect against forged files.
    static Key makeKey(std::string_view);

    /// @param folder Made with the first file. It must not be writable by others.
    /// @param maxSize Bytes of all files together. The oldest ones are deleted beyond that.
    FileCache(std::string folder, uint64_t maxSize);

    /// @param name Letters and digits only
    std::optional<std::string> load(const std::string& name, const Key&) noexcept;
    /// @return False if nothing was written
    bool save(const std::string& name, const Key&, std::string_view data) noexcept;
    void remove(const std::string& name) noexcept;
    /// Only looks if there is a file. `load` can still find that it is not usable.
    bool contains(const std::string& name) const noexcept;

    const std::string& getFolder() const { return folder; }

    /// How many calls of `load` returned a file, and how many did not
    std::size_t hits() const { return hitCount; }
    std::size_t misses() const { return missCount; }

private:
    std::optional<std::string> read(const std::string& name, const Key&) const;
    std::string path(const std::string& name) const;
    void trim() const;

    const std::string folder;
    const uint64_t maxSize;
    std::atomic<uint64_t> writtenSinceTrim;
    std::atomic<std::size_t> hitCount = 0;
    std::atomic<std::size_t> missCount = 0;
};

} // namespace util
} // namespace mln
