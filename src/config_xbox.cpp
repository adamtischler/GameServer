/** @file src/config_xbox.cpp */
#include "config_xbox.h"

#ifndef SUNSHINE_TESTS
  #include "xbox_provider.h"
#endif

#include <algorithm>
#include <cctype>
#include <nlohmann/json.hpp>

namespace config {
  xbox_t xbox;

  namespace {
    void consume(std::unordered_map<std::string, std::string> &vars, const char *key, bool &result) {
      const auto it = vars.find(key);
      if (it == vars.end()) {
        return;
      }
      auto value = it->second;
      std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
      });
      if (value == "1" || value == "true" || value == "yes" || value == "on" || value == "enabled") {
        result = true;
      } else if (value == "0" || value == "false" || value == "no" || value == "off" || value == "disabled") {
        result = false;
      }
      vars.erase(it);
    }
  }  // namespace

  xbox_t parse_xbox(std::unordered_map<std::string, std::string> &vars) {
    xbox_t result;
    consume(vars, "xbox_enabled", result.enabled);
    consume(vars, "xbox_auto_sync", result.auto_sync);
    consume(vars, "xbox_autosync_remove_uninstalled", result.autosync_remove_uninstalled);
    consume(vars, "xbox_catalog", result.catalog);
    if (const auto it = vars.find("xbox_exclude_games"); it != vars.end()) {
      const auto entries = nlohmann::json::parse(it->second, nullptr, false);
      if (entries.is_array()) {
        for (const auto &entry : entries) {
          id_name_t item;
          if (entry.is_string()) {
            item.id = entry.get<std::string>();
          } else if (entry.is_object()) {
            if (entry.contains("id") && entry["id"].is_string()) {
              item.id = entry["id"].get<std::string>();
            }
            if (entry.contains("name") && entry["name"].is_string()) {
              item.name = entry["name"].get<std::string>();
            }
          }
          if (!item.id.empty() || !item.name.empty()) {
            result.exclude_games_meta.push_back(std::move(item));
          }
        }
      }
      vars.erase(it);
    }
    return result;
  }

  void apply_xbox(std::unordered_map<std::string, std::string> &vars) {
    xbox = parse_xbox(vars);
#ifndef SUNSHINE_TESTS
    platf::xbox::configure(xbox);
#endif
  }
}  // namespace config
