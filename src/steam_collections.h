/**
 * @file src/steam_collections.h
 * @brief Read-only import of the collections a user made in the Steam client.
 *
 * Steam keeps collections in a per-account JSON document. This module only
 * reads local files; it never writes to Steam and needs no Web API key.
 */
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace platf::steam {
  struct collection_t {
    std::string id;
    std::string name;
    std::vector<std::uint32_t> app_ids;
  };

  // Parse userdata/<account>/config/cloudstorage/cloud-storage-namespace-1.json.
  // Malformed, deleted and unnamed entries are skipped. The built-in "hidden"
  // collection is omitted: hiding a game in Steam is not a category.
  std::vector<collection_t> parse_cloud_collections(std::string_view contents);

  // Categories written by Steam clients that predate collections
  // (userdata/<account>/7/remote/sharedconfig.vdf).
  std::vector<collection_t> parse_legacy_categories(const std::string &contents);

  // Account directory name (Steam3 account ID) of the most recent login in
  // config/loginusers.vdf, or an empty string.
  std::string most_recent_account(const std::string &login_users);

  // Collections of the account that used this Steam installation last. Other
  // accounts on a shared PC are never mixed in.
  std::vector<collection_t> read_collections(const std::filesystem::path &steam_root);

  // Sorted, duplicate-free collection names for each app ID.
  std::map<std::uint32_t, std::vector<std::string>> collections_by_app(const std::vector<collection_t> &collections);
}  // namespace platf::steam
