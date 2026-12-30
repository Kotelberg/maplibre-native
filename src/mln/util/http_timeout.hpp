#pragma once

#include <mln/storage/response.hpp>
#include <mln/util/chrono.hpp>

#include <optional>

namespace mln {
namespace http {

// Longest waits between retries, so that a map recovers soon after a long outage.
constexpr Seconds MAX_CONNECTION_RETRY_TIMEOUT{30};
// Longer than for connection errors: this server answers, so each retry adds to its load.
constexpr Seconds MAX_SERVER_RETRY_TIMEOUT{60};
// Only for a server that does not say how long to wait.
constexpr Seconds MAX_RATE_LIMIT_RETRY_TIMEOUT{60};

// Waits are random between half of the backoff and all of it, except for the time that a server asked for.
Duration errorRetryTimeout(Response::Error::Reason failedRequestReason,
                           uint32_t failedRequests,
                           std::optional<Timestamp> retryAfter = std::nullopt);

Duration expirationTimeout(std::optional<Timestamp> expires, uint32_t expiredRequests);

} // namespace http
} // namespace mln
