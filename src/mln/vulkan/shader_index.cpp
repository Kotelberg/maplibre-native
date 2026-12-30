#include <mln/vulkan/shader_index.hpp>

#include <mln/util/file_cache.hpp>

#include <algorithm>
#include <sstream>
#include <utility>

namespace mln {
namespace vulkan {

namespace {
constexpr const char* fileName = "shaders";
} // namespace

ShaderIndex::ShaderIndex(std::shared_ptr<util::FileCache> files_, const std::array<uint64_t, 2>& key_)
    : files(std::move(files_)),
      key(key_) {
    const auto data = files->load(fileName, key);
    if (!data) return;

    std::istringstream lines(*data);
    for (std::string name; std::getline(lines, name);) names.insert(name);
    complete = !names.empty() && std::ranges::all_of(names, [&](const auto& name) { return files->contains(name); });
    // Maps may not need the missing one any more, so the list starts again with those they do need
    if (!complete) names.clear();
}

bool ShaderIndex::contains(const std::string& name) const {
    std::scoped_lock lock(mutex);
    return names.contains(name);
}

void ShaderIndex::add(const std::string& name) {
    {
        std::scoped_lock lock(mutex);
        if (!names.insert(name).second) return;
    }
    // The render thread must not wait for the disk in `contains`
    std::scoped_lock writeLock(writeMutex);
    std::string data;
    {
        std::scoped_lock lock(mutex);
        for (const auto& known : names) data += known + "\n";
    }
    files->save(fileName, key, data);
}

} // namespace vulkan
} // namespace mln
