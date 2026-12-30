#include <mln/test/util.hpp>

#include <mln/util/logging.hpp>
#include <mln/util/http_timeout.hpp>

#include <algorithm>
#include <limits>
#include <optional>

using namespace mln;
using namespace mln::http;

TEST(HttpRetry, OtherError) {
    // Non-retryable
    ASSERT_EQ(Duration::max(), errorRetryTimeout(Response::Error::Reason::Other, 1));
}

TEST(HttpRetry, NotFound) {
    // Non-retryable
    ASSERT_EQ(Duration::max(), errorRetryTimeout(Response::Error::Reason::NotFound, 1));
}

namespace {

// Waits are random between half of the longest wait and all of it, and use that whole range.
void expectSpreadUpTo(Seconds longest,
                      Response::Error::Reason reason,
                      uint32_t failures,
                      std::optional<Timestamp> retryAfter = {}) {
    Duration least = Duration::max();
    Duration most = Duration::zero();
    for (int i = 0; i < 1000; ++i) {
        const Duration wait = errorRetryTimeout(reason, failures, retryAfter);
        least = std::min(least, wait);
        most = std::max(most, wait);
    }
    EXPECT_GE(least, Duration(longest) / 2) << failures << " failures";
    EXPECT_LT(least, Duration(longest) * 6 / 10) << failures << " failures";
    EXPECT_GT(most, Duration(longest) * 9 / 10) << failures << " failures";
    EXPECT_LE(most, longest) << failures << " failures";
}

// The wait doubles until it reaches the limit, then stays there, however long the outage lasts.
void expectBackoffUpTo(Seconds limit, Response::Error::Reason reason, uint32_t firstDoubling) {
    uint32_t failures = firstDoubling;
    for (Seconds wait{2}; wait < limit; wait *= 2) {
        expectSpreadUpTo(wait, reason, failures++);
    }
    for (const uint32_t many : {failures, failures + 1, 50u, std::numeric_limits<uint32_t>::max()}) {
        expectSpreadUpTo(limit, reason, many);
    }
}

} // namespace

TEST(HttpRetry, ServerError) {
    // 1-3 failures -> 1 sec
    expectSpreadUpTo(Seconds(1), Response::Error::Reason::Server, 1);
    expectSpreadUpTo(Seconds(1), Response::Error::Reason::Server, 3);

    // After 3, exponential backoff up to the limit
    expectBackoffUpTo(MAX_SERVER_RETRY_TIMEOUT, Response::Error::Reason::Server, 4);
}

TEST(HttpRetry, ConnectionError) {
    // Exponential backoff up to the limit
    expectSpreadUpTo(Seconds(1), Response::Error::Reason::Connection, 1);
    expectBackoffUpTo(MAX_CONNECTION_RETRY_TIMEOUT, Response::Error::Reason::Connection, 2);
}

TEST(HttpRetry, RateLimit) {
    // Pre-set value from header, which is not spread and does not grow
    const auto retryAfter = util::now() + Seconds(100);
    const auto wait = errorRetryTimeout(Response::Error::Reason::RateLimit, 5, retryAfter);
    EXPECT_LE(wait, Seconds(100));
    EXPECT_GE(wait, Seconds(98));

    // Without the header, never sooner than 5 sec, then exponential backoff up to the limit
    expectSpreadUpTo(Seconds(10), Response::Error::Reason::RateLimit, 1);
    expectSpreadUpTo(Seconds(20), Response::Error::Reason::RateLimit, 2);
    expectSpreadUpTo(Seconds(40), Response::Error::Reason::RateLimit, 3);
    for (const uint32_t many : {4u, 5u, 50u, std::numeric_limits<uint32_t>::max()}) {
        expectSpreadUpTo(MAX_RATE_LIMIT_RETRY_TIMEOUT, Response::Error::Reason::RateLimit, many);
    }

    // The same when the header gives no wait: zero seconds, or a time that has already passed
    for (const Seconds passed : {Seconds(0), Seconds(1), Seconds(1000)}) {
        const auto noWait = util::now() - passed;
        expectSpreadUpTo(Seconds(10), Response::Error::Reason::RateLimit, 1, noWait);
        expectSpreadUpTo(MAX_RATE_LIMIT_RETRY_TIMEOUT, Response::Error::Reason::RateLimit, 4, noWait);
    }
}

TEST(HttpRetry, ExpiredInitial) {
    // 1 sec timeout
    ASSERT_EQ(Seconds(1), expirationTimeout({util::now() + Seconds(1)}, 0));
}

TEST(HttpRetry, ExpiredSubsequent) {
    // exponential backoff
    ASSERT_EQ(Seconds(1), expirationTimeout({}, 1));
    ASSERT_EQ(Seconds(1u << 31), expirationTimeout({}, 50));
}

TEST(HttpRetry, ExpiredNotSet) {
    // No expires header set
    ASSERT_EQ(Duration::max(), expirationTimeout({}, 0));
    // Never expires
    ASSERT_EQ(Duration::max(), expirationTimeout({Timestamp::max()}, 0));
}
