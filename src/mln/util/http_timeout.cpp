#include <mln/util/http_timeout.hpp>
#include <mln/util/constants.hpp>
#include <mln/util/instrumentation.hpp>

#include <algorithm>
#include <cassert>
#include <random>

namespace mln {
namespace http {

namespace {

// Picks a random wait between half of the longest one and all of it, so that clients which failed together, such as
// all open maps after an outage, do not come back together.
Duration spread(Duration longest) {
    thread_local std::minstd_rand engine{std::random_device{}()};
    return longest / 2 + Duration(std::uniform_int_distribution<Duration::rep>(0, (longest / 2).count())(engine));
}

} // namespace

Duration errorRetryTimeout(Response::Error::Reason failedRequestReason,
                           uint32_t failedRequests,
                           std::optional<Timestamp> retryAfter) {
    MLN_TRACE_FUNC();

    if (failedRequestReason == Response::Error::Reason::Server) {
        // Retry after one second three times, then start exponential backoff up to the limit.
        return spread(std::min(Seconds(failedRequests <= 3 ? 1 : 1u << std::min(failedRequests - 3, 31u)),
                               MAX_SERVER_RETRY_TIMEOUT));
    } else if (failedRequestReason == Response::Error::Reason::Connection) {
        // Immediate exponential backoff up to the limit.
        assert(failedRequests > 0);
        return spread(std::min(Seconds(1u << std::min(failedRequests - 1, 31u)), MAX_CONNECTION_RETRY_TIMEOUT));
    } else if (failedRequestReason == Response::Error::Reason::RateLimit) {
        // A time that is zero or has passed gives no wait, which would send the next request at once.
        const Seconds remaining = retryAfter ? *retryAfter - util::now() : Seconds::zero();
        if (remaining > Seconds::zero()) {
            return remaining;
        } else {
            // Exponential backoff up to the limit. The shortest wait is the default.
            return spread(std::min(Seconds(2 * util::DEFAULT_RATE_LIMIT_TIMEOUT) *
                                       (1u << std::min(failedRequests - 1, 31u)),
                                   MAX_RATE_LIMIT_RETRY_TIMEOUT));
        }
    } else {
        // No error, or not an error that triggers retries.
        return Duration::max();
    }
}

Duration expirationTimeout(std::optional<Timestamp> expires, uint32_t expiredRequests) {
    if (expiredRequests) {
        return Seconds(1u << std::min(expiredRequests - 1, 31u));
    }
    if (expires) {
        const Seconds remaining = std::max(Seconds::zero(), *expires - util::now());
        // An expiry too far off for Duration's nanoseconds, such as Timestamp::max(), never comes.
        return remaining < std::chrono::floor<Seconds>(Duration::max()) ? Duration(remaining) : Duration::max();
    }
    return Duration::max();
}

} // namespace http
} // namespace mln
