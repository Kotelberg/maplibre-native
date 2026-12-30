#include <mln/util/file_cache.hpp>

#include <mln/util/filesystem.hpp>
#include <mln/util/instrumentation.hpp>
#include <mln/util/io.hpp>
#include <mln/util/logging.hpp>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <system_error>
#include <vector>

namespace mln {
namespace util {

namespace {

namespace fs = std::filesystem;

constexpr std::string_view fileExtension = ".cache";
constexpr std::string_view temporaryExtension = ".tmp";
constexpr auto temporaryLifetime = std::chrono::hours(1);

struct Header {
    std::array<char, 8> magic{'M', 'L', 'N', 'C', 'A', 'C', 'H', 'E'};
    uint64_t version = 1;
    FileCache::Key key{};
    uint64_t size = 0;
    uint64_t checksum = 0;
};
static_assert(sizeof(Header) == 48, "The header is written as it is in memory");

/// MurmurHash64A by Austin Appleby, which is in the public domain
uint64_t hash64(std::string_view data, uint64_t seed) {
    constexpr uint64_t m = 0xc6a4a7935bd1e995;
    constexpr int r = 47;
    uint64_t h = seed ^ (data.size() * m);

    while (data.size() >= sizeof(uint64_t)) {
        uint64_t k;
        std::memcpy(&k, data.data(), sizeof(k));
        k *= m;
        k ^= k >> r;
        h = (h ^ (k * m)) * m;
        data.remove_prefix(sizeof(k));
    }
    if (!data.empty()) {
        uint64_t k = 0;
        std::memcpy(&k, data.data(), data.size());
        h = (h ^ k) * m;
    }

    h ^= h >> r;
    h *= m;
    return h ^ (h >> r);
}

} // namespace

FileCache::Key FileCache::makeKey(const std::string_view content) {
    return {hash64(content, 0), hash64(content, 0x9e3779b97f4a7c15)};
}

FileCache::FileCache(std::string folder_, uint64_t maxSize_)
    : folder(std::move(folder_)),
      maxSize(maxSize_),
      writtenSinceTrim(maxSize_) {}

std::string FileCache::path(const std::string& name) const {
    return folder + "/" + name + std::string(fileExtension);
}

std::optional<std::string> FileCache::load(const std::string& name, const Key& key) noexcept {
    MLN_TRACE_FUNC();

    std::optional<std::string> data;
    try {
        data = read(name, key);
    } catch (...) { // NOLINT(bugprone-empty-catch)
    }
    ++(data ? hitCount : missCount);
    return data;
}

std::optional<std::string> FileCache::read(const std::string& name, const Key& key) const {
    std::ifstream file(pathFromUTF8(path(name)), std::ios::binary | std::ios::ate);
    if (!file) return std::nullopt;
    const auto end = static_cast<std::streamoff>(file.tellg());
    file.seekg(0);

    Header header;
    const Header expected;
    if (!file.read(reinterpret_cast<char*>(&header), sizeof(header)) || header.magic != expected.magic ||
        header.version != expected.version || header.key != key || header.size > maxSize ||
        end != static_cast<std::streamoff>(sizeof(header) + header.size)) {
        return std::nullopt;
    }

    std::string data(static_cast<std::size_t>(header.size), '\0');
    if (!file.read(data.data(), static_cast<std::streamsize>(data.size())) || hash64(data, 0) != header.checksum) {
        return std::nullopt;
    }
    return data;
}

bool FileCache::save(const std::string& name, const Key& key, const std::string_view data) noexcept try {
    MLN_TRACE_FUNC();

    if (data.size() > maxSize) return false;

    Header header;
    header.key = key;
    header.size = data.size();
    header.checksum = hash64(data, 0);
    std::string content(reinterpret_cast<const char*>(&header), sizeof(header));
    content += data;

    std::error_code error;
    fs::create_directories(pathFromUTF8(folder), error);

    std::random_device random;
    const auto file = path(name);
    const auto temporary = file + "." + std::to_string(random()) + std::to_string(random()) +
                           std::string(temporaryExtension);
    bool written = false;
    try {
        write_file(temporary, content);
        fs::rename(pathFromUTF8(temporary), pathFromUTF8(file), error);
        written = !error;
    } catch (...) { // NOLINT(bugprone-empty-catch)
    }
    if (!written) {
        fs::remove(pathFromUTF8(temporary), error);
        Log::Warning(Event::General, "Could not write to the cache: " + file);
        return false;
    }

    // Reading the folder is only worth it now and then
    if (writtenSinceTrim.fetch_add(content.size()) + content.size() > maxSize / 8) {
        writtenSinceTrim = 0;
        trim();
    }
    return true;
} catch (...) {
    return false;
}

void FileCache::remove(const std::string& name) noexcept try {
    std::error_code error;
    fs::remove(pathFromUTF8(path(name)), error);
} catch (...) { // NOLINT(bugprone-empty-catch)
}

bool FileCache::contains(const std::string& name) const noexcept try {
    std::error_code error;
    return fs::exists(pathFromUTF8(path(name)), error);
} catch (...) {
    return false;
}

void FileCache::trim() const {
    struct File {
        fs::path path;
        fs::file_time_type time;
        uint64_t size;
    };
    std::vector<File> files;
    uint64_t total = 0;

    std::error_code error;
    const auto now = fs::file_time_type::clock::now();
    for (fs::directory_iterator it(pathFromUTF8(folder), error), end; !error && it != end; it.increment(error)) {
        // Another process can delete files meanwhile
        std::error_code fileError;
        const auto time = it->last_write_time(fileError);
        const auto size = it->file_size(fileError);
        if (fileError) continue;
        const auto extension = it->path().extension();
        if (extension == temporaryExtension) {
            // Left behind by a process that ended while it was writing
            if (now - time > temporaryLifetime) fs::remove(it->path(), fileError);
        } else if (extension == fileExtension) {
            files.push_back({it->path(), time, size});
            total += size;
        }
    }

    std::ranges::sort(files, {}, &File::time);
    for (const auto& file : files) {
        if (total <= maxSize) break;
        if (fs::remove(file.path, error)) total -= file.size;
    }
}

} // namespace util
} // namespace mln
