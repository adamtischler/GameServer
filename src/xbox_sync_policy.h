/** @file src/xbox_sync_policy.h */
#pragma once

#include "config_playnite.h"
#include "xbox_library.h"

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace platf::xbox::sync::policy {
  // Stable application UUID, so a client keeps its shortcut across reinstalls.
  std::string canonical_app_uuid(const std::string &package_family);
  // Update entries marked xbox-managed and add new games. Entries the user made
  // are left alone. Returns whether root changed.
  bool reconcile(nlohmann::json &root, const std::vector<game_t> &games, bool remove_uninstalled = true, const std::vector<config::id_name_t> &exclusions = {});
}  // namespace platf::xbox::sync::policy
