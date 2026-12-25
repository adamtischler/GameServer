/**
 * @file src/home.h
 * @brief Identity and settings of Home, the start screen inside a stream.
 */
#pragma once

#include <atomic>
#include <string>
#include <string_view>
#include <unordered_map>

namespace home {
  // Fixed so that a client keeps its shortcut to Home across host updates.
  inline constexpr char app_uuid[] = "7a4e3f10-52c8-5b6d-9e21-686f6d650001";

  inline bool is_home(std::string_view uuid) {
    return uuid == app_uuid;
  }

  enum class mode_e {
    off,  // Clients see every game and never land on Home
    first,  // Home is offered next to the games
    only  // Clients see just Home and pick a game from inside the stream
  };

  struct settings_t {
    mode_e mode = mode_e::only;
    std::string browser;  // Empty finds an installed Edge, Chrome or Chromium
  };

  extern settings_t settings;

  settings_t parse_settings(std::unordered_map<std::string, std::string> &vars);

  // Whether an entry belongs in the list a client sees before connecting. The
  // remote control tiles are not applications and are decided elsewhere.
  bool listed(mode_e mode, bool surface_available, std::string_view uuid);

  // Raise Home from code that must not depend on the window implementation,
  // such as the keyboard shortcut handler.
  inline std::atomic<void (*)()> show_handler {nullptr};
}  // namespace home
