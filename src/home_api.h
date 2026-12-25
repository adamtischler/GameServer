/**
 * @file src/home_api.h
 * @brief What Home and the companion app can do, independent of transport.
 *
 * The Home page reaches these over the web UI port and the companion over the
 * paired-client port. Both adapters authenticate first and then call these, so
 * the two always behave the same. The contract is docs/gameserver-home.md.
 */
#pragma once

#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>

namespace home::api {
  inline constexpr int version = 1;

  struct reply_t {
    int status = 200;
    nlohmann::json body;
  };

  // Who is asking. The Home page acts for whoever is streaming; a companion
  // may only steer its own stream.
  struct caller_t {
    std::optional<std::string> client_uuid;
  };

  reply_t library(const caller_t &caller);
  reply_t session(const caller_t &caller);
  // Titles the user can install. Optional provider and search text.
  reply_t installable(const std::string &provider, const std::string &search);
  reply_t installs();
  // {"provider": "steam"|"xbox", "id": "..."}
  reply_t install(const nlohmann::json &input);
  // {"uuid": "..."} Replace the running application in the caller's stream.
  reply_t launch(const nlohmann::json &input, const caller_t &caller);
  // {"action": "show"|"hide"|"quit"}
  reply_t control(const nlohmann::json &input, const caller_t &caller);
  // {"id": "..."} One of the fixed desktop actions listed by library().
  reply_t action(const nlohmann::json &input, const caller_t &caller);

  // Parse a request body without throwing. Non-objects become an empty object.
  nlohmann::json parse_body(const std::string &text);
}  // namespace home::api
