/**
 * @file src/xbox_provider.h
 * @brief Host side of the Xbox library: drive scan, sync and catalogue cache.
 */
#pragma once

#include "config_xbox.h"
#include "xbox_library.h"

#include <vector>

namespace platf::xbox {
  // The Xbox app only exists on Windows.
  bool supported();
  // Installed games on every fixed drive.
  std::vector<game_t> discover();
  // Game Pass titles, installed or not. Returns the last downloaded list and
  // refreshes it in the background when it is older than a day.
  std::vector<game_t> catalog();

  void configure(const config::xbox_t &settings);
  // Copy the library into the application list. Returns whether it changed.
  bool sync_now(const config::xbox_t &settings);
  void start();
  void stop();
}  // namespace platf::xbox
