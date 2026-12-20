/** @file src/xbox_game.h
 * Xbox app (Microsoft Store and PC Game Pass) game records shared by discovery, sync and the web API.
 */
#pragma once

#include <filesystem>
#include <string>

namespace platf::xbox {
  struct game_t {
    // Application User Model ID, "<PackageFamilyName>!<AppId>": what shell:AppsFolder launches.
    std::string aumid;
    std::string package_family;
    std::string package_full_name;
    std::string app_id;
    std::string name;
    // Xbox title ID from MicrosoftGame.config, when the package has one.
    std::string title_id;
    std::filesystem::path install_dir;
    // Square tile from the package; after artwork preparation, a copy in the host's own folder.
    std::filesystem::path logo_path;
  };
}  // namespace platf::xbox
