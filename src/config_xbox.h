/** @file src/config_xbox.h
 * Xbox app (Microsoft Store / PC Game Pass) library settings.
 */
#pragma once

#include "config_playnite.h"

#include <string>
#include <unordered_map>
#include <vector>

namespace config {
  struct xbox_t {
    bool enabled = true;
    // Off by default like Steam's; the Library page turns it on in one click.
    bool auto_sync = false;
    bool autosync_remove_uninstalled = true;
    // Games the user removed from the library: by AUMID or package family (id), or by name.
    std::vector<id_name_t> exclude_games_meta;
  };

  extern xbox_t xbox;
  // Consumes xbox_enabled, xbox_auto_sync, xbox_autosync_remove_uninstalled and xbox_exclude_games
  // (a JSON array of {"id","name"} or a comma-separated list).
  xbox_t parse_xbox(std::unordered_map<std::string, std::string> &vars);
  xbox_t normalize_xbox_policy(xbox_t value, bool windows_host);
  void apply_xbox(std::unordered_map<std::string, std::string> &vars);
}  // namespace config
