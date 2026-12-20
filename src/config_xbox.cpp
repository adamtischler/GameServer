/** @file src/config_xbox.cpp */
#include "config_xbox.h"

#if !defined(SUNSHINE_TESTS) && defined(_WIN32)
  #include "xbox_auto_sync.h"
#endif

#include <algorithm>
#include <cctype>
#include <nlohmann/json.hpp>
#include <sstream>
#include <utility>

namespace config {
  xbox_t xbox;

  namespace {
    bool parse_bool(std::string value, bool fallback) {
      std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
      });
      if (value == "1" || value == "true" || value == "yes" || value == "on") return true;
      if (value == "0" || value == "false" || value == "no" || value == "off") return false;
      return fallback;
    }

    void consume_bool(std::unordered_map<std::string, std::string> &vars, const char *key, bool &value) {
      if (const auto iterator = vars.find(key); iterator != vars.end()) {
        value = parse_bool(iterator->second, value);
        vars.erase(iterator);
      }
    }

    std::string trim(const std::string &value) {
      const auto first = value.find_first_not_of(" \t\r\n");
      if (first == std::string::npos) return {};
      const auto last = value.find_last_not_of(" \t\r\n");
      return value.substr(first, last - first + 1);
    }

    void parse_exclusions(std::unordered_map<std::string, std::string> &vars, xbox_t &result) {
      const auto iterator = vars.find("xbox_exclude_games");
      if (iterator == vars.end()) return;
      const auto raw = iterator->second;
      vars.erase(iterator);
      if (trim(raw).empty()) return;
      try {
        const auto json = nlohmann::json::parse(raw);
        if (json.is_array()) {
          for (const auto &item : json) {
            id_name_t entry;
            if (item.is_object()) {
              entry.id = item.value("id", std::string {});
              entry.name = item.value("name", std::string {});
            } else if (item.is_string()) {
              entry.id = item.get<std::string>();
            }
            if (!entry.id.empty() || !entry.name.empty()) result.exclude_games_meta.push_back(std::move(entry));
          }
          return;
        }
      } catch (...) {
      }
      std::stringstream stream {raw};
      for (std::string item; std::getline(stream, item, ',');) {
        item = trim(item);
        if (!item.empty()) result.exclude_games_meta.push_back({item, {}});
      }
    }
  }  // namespace

  xbox_t normalize_xbox_policy(xbox_t value, bool windows_host) {
    if (!windows_host) {
      value.enabled = false;
      value.auto_sync = false;
    }
    return value;
  }

  xbox_t parse_xbox(std::unordered_map<std::string, std::string> &vars) {
    xbox_t result;
    consume_bool(vars, "xbox_enabled", result.enabled);
    consume_bool(vars, "xbox_auto_sync", result.auto_sync);
    consume_bool(vars, "xbox_autosync_remove_uninstalled", result.autosync_remove_uninstalled);
    parse_exclusions(vars, result);
#if defined(_WIN32)
    return normalize_xbox_policy(std::move(result), true);
#else
    return normalize_xbox_policy(std::move(result), false);
#endif
  }

  void apply_xbox(std::unordered_map<std::string, std::string> &vars) {
    xbox = parse_xbox(vars);
#if !defined(SUNSHINE_TESTS) && defined(_WIN32)
    // The background thread re-syncs as soon as its settings change, so an exclusion saved from the
    // Library page removes the game right away.
    platf::xbox::autosync::configure({
      .enabled = xbox.enabled,
      .auto_sync = xbox.auto_sync,
      .remove_uninstalled = xbox.autosync_remove_uninstalled,
      .exclusions = xbox.exclude_games_meta,
    });
#endif
  }
}  // namespace config
