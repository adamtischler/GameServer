/** @file src/xbox_sync_policy.h
 * Pure rules for adding, updating and removing Xbox games in the application list.
 */
#pragma once

#include "config_playnite.h"
#include "xbox_game.h"

#include <cstdint>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace platf::xbox::sync::policy {
  // Stable per game, so library entries keep their identity across package updates.
  std::string canonical_app_uuid(const std::string &aumid);
  // Runs in the user's session; shell:AppsFolder starts Store/Game Pass apps by AUMID.
  std::string launch_command(const std::string &aumid);
  bool is_excluded(const game_t &game, const std::vector<config::id_name_t> &exclusions);
  std::vector<game_t> filter_games(const std::vector<game_t> &games,
                                   const std::vector<config::id_name_t> &exclusions);
  std::uint64_t source_fingerprint(const std::vector<game_t> &games);
  // Adds new games, refreshes entries this sync owns ("xbox-managed": "auto"), and removes owned
  // entries for excluded or (when remove_uninstalled) uninstalled games. Returns true on any change.
  bool reconcile(nlohmann::json &root, const std::vector<game_t> &games, bool remove_uninstalled = true,
                 const std::vector<config::id_name_t> &exclusions = {});
}  // namespace platf::xbox::sync::policy
