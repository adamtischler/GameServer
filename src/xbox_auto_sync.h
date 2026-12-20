/** @file src/xbox_auto_sync.h
 * Keeps Xbox games in the application list in step with what is installed (Windows only).
 */
#pragma once

#include "config_playnite.h"

#include <vector>

namespace platf::xbox::autosync {
  struct settings_t {
    bool enabled = true;
    bool auto_sync = false;
    bool remove_uninstalled = true;
    std::vector<config::id_name_t> exclusions;
  };

  void configure(settings_t settings);
  void start();
  void stop();
  // One sync pass now, whatever the auto_sync setting. Returns true when the application list changed.
  bool sync_now(const settings_t &settings);
}  // namespace platf::xbox::autosync
