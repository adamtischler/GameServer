/** @file src/platform/windows/xbox_integration.h
 * Finds Xbox app (Microsoft Store / PC Game Pass) games installed for the signed-in user.
 */
#pragma once

#include "src/xbox_game.h"

#include <filesystem>
#include <vector>

namespace platf::xbox {
  // True when the signed-in user's package list can be read (someone is signed in).
  bool available();

  // Games are packages with a MicrosoftGame.config and at least one application shown in the
  // Start menu. Add-ons, season passes and "launch tracker" packages also ship a
  // MicrosoftGame.config but hide their application (AppListEntry="none"), so they are skipped.
  // A package with several visible applications (for example campaign, multiplayer and zombies)
  // yields one game: the main application its MicrosoftGame.config lists first.
  std::vector<game_t> discover();

  // Copies each game's tile into <appdata>/covers/xbox and points logo_path at the copy, because
  // package folders change on every game update.
  void prepare_artwork(std::vector<game_t> &games, const std::filesystem::path &appdata);
}  // namespace platf::xbox
