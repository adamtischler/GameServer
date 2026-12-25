/** @file src/config_xbox.h */
#pragma once

#include "config_playnite.h"

#include <string>
#include <unordered_map>
#include <vector>

namespace config {
  struct xbox_t {
    bool enabled = false;
    bool auto_sync = true;
    bool autosync_remove_uninstalled = true;
    // List Game Pass titles that are not installed yet. Asks Microsoft's
    // public catalogue service, at most once a day.
    bool catalog = true;
    std::vector<id_name_t> exclude_games_meta;
  };

  extern xbox_t xbox;

  xbox_t parse_xbox(std::unordered_map<std::string, std::string> &vars);
  void apply_xbox(std::unordered_map<std::string, std::string> &vars);
}  // namespace config
