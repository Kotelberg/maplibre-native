#include <mln/test/util.hpp>

#include <mln/util/logging.hpp>
#include <mln/util/http_timeout.hpp>

#include <limits>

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

// The wait doubles until it reaches the limit, then stays there, however long the outage lasts.
void expectBackoffUpTo(Seconds limit, Response::Error::Reason reason, uint32_t firstDoubling) {
    uint32_t failures = firstDoubling;
    for (Seconds wait{2}; wait < limit; wait *= 2) {
        EXPECT_EQ(wait, errorRetryTimeout(reason, failures++));
    }
    for (const uint32_t many : {failures, failures + 1, 50u, std::numeric_limits<uint32_t>::max()}) {
        EXPECT_EQ(limit, errorRetryTimeout(reason, many)) << many << " failures";
    }
}

} // namespace

TEST(HttpRetry, ServerError) {
    // 1-3 failures -> 1 sec
    ASSERT_EQ(Seconds(1), errorRetryTimeout(Response::Error::Reason::Server, 1));
    ASSERT_EQ(Seconds(1), errorRetryTimeout(Response::Error::Reason::Server, 3));

    // After 3, exponential backoff up to the limit
    expectBackoffUpTo(MAX_SERVER_RETRY_TIMEOUT, Response::Error::Reason::Server, 4);
}

TEST(HttpRetry, ConnectionError) {
    // Exponential backoff up to the limit
    ASSERT_EQ(Seconds(1), errorRetryTimeout(Response::Error::Reason::Connection, 1));
    expectBackoffUpTo(MAX_CONNECTION_RETRY_TIMEOUT, Response::Error::Reason::Connection, 2);
}

TEST(HttpRetry, RateLimit) {
    // Pre-set value from header
    ASSERT_EQ(Seconds(1), errorRetryTimeout(Response::Error::Reason::Server, 1, {util::now() + Seconds(1)}));

    // Default
    ASSERT_EQ(Seconds(5), errorRetryTimeout(Response::Error::Reason::RateLimit, 1, {}));

    // A retry time that has already passed retries at once
    ASSERT_EQ(Duration::zero(), errorRetryTimeout(Response::Error::Reason::RateLimit, 1, {util::now() - Seconds(1)}));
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
