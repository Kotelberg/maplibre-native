#include <mln/test/util.hpp>

#include <mln/util/file_cache.hpp>
#include <mln/util/io.hpp>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

using namespace mln;
namespace fs = std::filesystem;

namespace {

constexpr uint64_t maxSize = 1024 * 1024;
const auto key = util::FileCache::makeKey("source");

class FileCacheTest : public ::testing::Test {
protected:
    const std::string folder = (fs::temp_directory_path() / "mln-file-cache-test" /
                                ::testing::UnitTest::GetInstance()->current_test_info()->name())
                                   .string();
    const std::string file = folder + "/a.cache";
    util::FileCache cache{folder, maxSize};

    void SetUp() override { fs::remove_all(folder); }
    void TearDown() override { fs::remove_all(folder); }

    std::size_t fileCount() const {
        return static_cast<std::size_t>(std::distance(fs::directory_iterator(folder), fs::directory_iterator()));
    }
};

} // namespace

TEST_F(FileCacheTest, ReturnsWhatWasSaved) {
    EXPECT_FALSE(cache.load("a", key));

    const std::string data("a\0b\xff", 4);
    EXPECT_TRUE(cache.save("a", key, data));
    EXPECT_EQ(data, cache.load("a", key));
    EXPECT_EQ(data, util::FileCache(folder, maxSize).load("a", key));

    EXPECT_TRUE(cache.save("a", key, "newer"));
    EXPECT_EQ("newer", cache.load("a", key));
    EXPECT_EQ(1u, fileCount());

    cache.remove("a");
    EXPECT_FALSE(cache.load("a", key));
}

TEST_F(FileCacheTest, KeyHasToMatch) {
    EXPECT_NE(key, util::FileCache::makeKey("sourcf"));
    EXPECT_NE(util::FileCache::makeKey(""), util::FileCache::makeKey(std::string(1, '\0')));

    ASSERT_TRUE(cache.save("a", key, "data"));
    EXPECT_FALSE(cache.load("a", util::FileCache::makeKey("other")));
}

// Whatever a file holds, it is either what was saved or missing.
TEST_F(FileCacheTest, DamagedFilesCountAsMissing) {
    ASSERT_TRUE(cache.save("a", key, "some data that is longer than a word"));
    const auto good = util::read_file(file);

    for (std::size_t length = 0; length < good.size(); ++length) {
        util::write_file(file, good.substr(0, length));
        EXPECT_FALSE(cache.load("a", key)) << "cut off at " << length;
    }
    for (std::size_t position = 0; position < good.size(); ++position) {
        auto damaged = good;
        damaged[position] ^= 0x10;
        util::write_file(file, damaged);
        EXPECT_FALSE(cache.load("a", key)) << "changed at " << position;
    }
    util::write_file(file, good + "x");
    EXPECT_FALSE(cache.load("a", key));
    util::write_file(file, std::string(good.size(), '\xff'));
    EXPECT_FALSE(cache.load("a", key));

    // The next save repairs it
    EXPECT_TRUE(cache.save("a", key, "data"));
    EXPECT_EQ("data", cache.load("a", key));
}

TEST_F(FileCacheTest, UnusableFolder) {
    // A file is where the folder should be
    fs::create_directories(fs::path(folder).parent_path());
    util::write_file(folder, "");
    EXPECT_FALSE(cache.save("a", key, "data"));
    EXPECT_FALSE(cache.load("a", key));
    fs::remove(folder);

    // A folder is where the file should be
    fs::create_directories(file + "/content");
    EXPECT_FALSE(cache.save("a", key, "data"));
    EXPECT_FALSE(cache.load("a", key));
    EXPECT_EQ(1u, fileCount());

#ifndef _WIN32
    fs::permissions(folder, fs::perms::owner_read | fs::perms::owner_exec);
    EXPECT_FALSE(cache.save("b", key, "data"));
    fs::permissions(folder, fs::perms::owner_all);
#endif
}

TEST_F(FileCacheTest, DeletesTheOldestBeyondTheLimit) {
    const std::string big(maxSize / 4, 'x');
    const auto now = fs::file_time_type::clock::now();
    for (const int i : {0, 1, 2, 3, 4, 5}) {
        ASSERT_TRUE(cache.save(std::to_string(i), key, big));
        fs::last_write_time(folder + "/" + std::to_string(i) + ".cache", now - std::chrono::minutes(60 - i));
    }
    EXPECT_FALSE(cache.load("0", key));
    EXPECT_FALSE(cache.load("1", key));
    EXPECT_FALSE(cache.load("2", key));
    EXPECT_TRUE(cache.load("3", key));
    EXPECT_TRUE(cache.load("4", key));
    EXPECT_TRUE(cache.load("5", key));

    EXPECT_FALSE(cache.save("6", key, std::string(maxSize + 1, 'x')));
    EXPECT_EQ(3u, fileCount());
}

TEST_F(FileCacheTest, DeletesOnlyItsOwnFiles) {
    fs::create_directories(folder);
    const auto old = fs::file_time_type::clock::now() - std::chrono::hours(2);
    for (const char* name : {"/other.txt", "/a.cache.1.tmp", "/a.cache.2.tmp"}) {
        util::write_file(folder + name, std::string(maxSize, 'x'));
    }
    fs::last_write_time(folder + "/other.txt", old);
    fs::last_write_time(folder + "/a.cache.1.tmp", old);

    ASSERT_TRUE(cache.save("a", key, "data"));
    EXPECT_TRUE(fs::exists(folder + "/other.txt"));
    EXPECT_FALSE(fs::exists(folder + "/a.cache.1.tmp"));
    // Somebody may still be writing this one
    EXPECT_TRUE(fs::exists(folder + "/a.cache.2.tmp"));
}

// Two maps or two processes use the same files at once.
TEST_F(FileCacheTest, ReadersNeverSeeHalfAFile) {
    std::atomic<bool> done = false;
    std::atomic<int> wrong = 0;
    ASSERT_TRUE(cache.save("a", key, std::string(100000, 'a')));

    std::vector<std::thread> threads;
    for (const char letter : {'b', 'c'}) {
        threads.emplace_back([&, letter] {
            util::FileCache writer(folder, maxSize);
            for (int i = 0; i < 100; ++i) writer.save("a", key, std::string(100000 + i, letter));
        });
    }
    std::thread reader([&] {
        while (!done) {
            const auto data = cache.load("a", key);
            if (!data || data->size() < 100000 || data->find_first_not_of(data->front()) != std::string::npos) ++wrong;
        }
    });
    for (auto& thread : threads) thread.join();
    done = true;
    reader.join();
    EXPECT_EQ(0, wrong);
    EXPECT_EQ(1u, fileCount());
}
