/**
 * @file src/xbox_library.h
 * @brief Read installed Xbox app games and the Game Pass catalogue.
 *
 * Everything here is plain parsing so it can be tested on any platform. The
 * Windows drive scan, downloads and launching live in xbox_provider.cpp.
 */
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace platf::xbox {
  struct game_t {
    std::string package_family;  // Identity used for syncing, e.g. Contoso.Game_8wekyb3d8bbwe
    std::string application_id;  // Entry point inside the package
    std::string store_id;  // 12 character Microsoft Store product ID, when known
    std::string name;
    std::string image_url;  // Store artwork for games that are not installed
    std::filesystem::path install_dir;
    std::filesystem::path image_path;
    bool installed = false;
  };

  // PackageFamilyName derived from a manifest identity, the way Windows does it.
  std::string package_family_name(const std::string &name, const std::string &publisher);

  // Folders listed in a drive's .GamingRoot file. The entries are relative to
  // the drive; anything absolute or escaping it is dropped.
  std::vector<std::filesystem::path> parse_gaming_root(std::string_view contents);

  // One MicrosoftGame.config document. content_dir is the folder it came from.
  std::optional<game_t> parse_game_config(const std::string &xml, const std::filesystem::path &content_dir);

  // Installed games below XboxGames style library folders.
  std::vector<game_t> scan_libraries(const std::vector<std::filesystem::path> &libraries);

  bool valid_store_id(std::string_view id);
  // Command line that starts an installed game, or empty when the identity is unusable.
  std::string launch_command(const game_t &game);
  // Opens the game's page in the Xbox app, where the user confirms the install.
  std::string install_uri(std::string_view store_id);

  // Product IDs from a Game Pass list, in the order Microsoft returned them.
  std::vector<std::string> parse_catalog_ids(const std::string &json);
  // Titles and artwork from the product lookup for those IDs.
  std::vector<game_t> parse_catalog_products(const std::string &json);
}  // namespace platf::xbox
