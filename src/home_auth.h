/**
 * @file src/home_auth.h
 * @brief Credentials for the Home page shown inside a stream.
 *
 * Whoever holds the controller can use Home, so it must not inherit the
 * administrator's web login. The page gets a token that only opens the Home
 * API. The token never appears on a command line: the browser is started with
 * a one-time code that it exchanges for the token.
 */
#pragma once

#include <chrono>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

namespace home {
  class credentials_t {
  public:
    using clock = std::chrono::steady_clock;

    static constexpr auto code_lifetime = std::chrono::minutes {2};

    // A new one-time code. Only the latest one is accepted.
    std::string issue_code(clock::time_point now = clock::now());
    // Exchange a code for the token. Fails for a used, old or unknown code.
    std::optional<std::string> redeem(std::string_view code, clock::time_point now = clock::now());
    bool authorized(std::string_view token) const;
    // Sign out the page, for when the session ends.
    void revoke();

  private:
    mutable std::mutex mutex_;
    std::string code_;
    clock::time_point code_expires_ {};
    std::string token_;
  };

  credentials_t &credentials();
}  // namespace home
