/** @file src/home.cpp */
#include "home.h"

#include <algorithm>
#include <cctype>

namespace home {
  settings_t settings;

  settings_t parse_settings(std::unordered_map<std::string, std::string> &vars) {
    settings_t result;
    if (const auto it = vars.find("home_mode"); it != vars.end()) {
      auto value = it->second;
      std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
      });
      if (value == "off" || value == "disabled") {
        result.mode = mode_e::off;
      } else if (value == "first") {
        result.mode = mode_e::first;
      }
      vars.erase(it);
    }
    if (const auto it = vars.find("home_browser"); it != vars.end()) {
      result.browser = it->second;
      vars.erase(it);
    }
    return result;
  }

  bool listed(mode_e mode, bool surface_available, std::string_view uuid) {
    if (mode == mode_e::off || !surface_available) {
      // Never offer a start screen that cannot open, or hide the games behind it.
      return !is_home(uuid);
    }
    return mode == mode_e::first || is_home(uuid);
  }
}  // namespace home
