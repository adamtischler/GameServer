/** @file src/steam_collections.cpp */
#include "steam_collections.h"

#include "steam_integration.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>

namespace fs = std::filesystem;

namespace platf::steam {
  namespace {
    constexpr std::string_view collection_prefix = "user-collections.";
    // SteamID64 of account 0 in the public individual-account universe.
    constexpr std::uint64_t steam_id64_base = 76561197960265728ULL;
    // A collection document is a few hundred KiB for very large libraries.
    constexpr std::uintmax_t max_document_bytes = 32U * 1024U * 1024U;
    constexpr std::size_t max_name_length = 128;

    std::optional<std::string> read_text(const fs::path &path) {
      std::error_code ec;
      const auto size = fs::file_size(path, ec);
      if (ec || size == 0 || size > max_document_bytes) {
        return std::nullopt;
      }
      std::ifstream input(path, std::ios::binary);
      if (!input) {
        return std::nullopt;
      }
      return std::string {std::istreambuf_iterator<char>(input), {}};
    }

    std::string trimmed(std::string value) {
      const auto begin = value.find_first_not_of(" \t\r\n");
      if (begin == std::string::npos) {
        return {};
      }
      value = value.substr(begin, value.find_last_not_of(" \t\r\n") - begin + 1);
      return value.size() > max_name_length ? std::string {} : value;
    }

    std::vector<std::uint32_t> app_ids(const nlohmann::json &value, const char *key) {
      std::vector<std::uint32_t> result;
      const auto entries = value.find(key);
      if (entries == value.end() || !entries->is_array()) {
        return result;
      }
      for (const auto &entry : *entries) {
        // Non-Steam shortcuts use 64-bit IDs, which have no store app.
        if (entry.is_number_unsigned() && entry.get<std::uint64_t>() > 0 && entry.get<std::uint64_t>() <= UINT32_MAX) {
          result.push_back(entry.get<std::uint32_t>());
        }
      }
      return result;
    }
  }  // namespace

  std::vector<collection_t> parse_cloud_collections(std::string_view contents) {
    std::vector<collection_t> result;
    const auto document = nlohmann::json::parse(contents, nullptr, false);
    if (!document.is_array()) {
      return result;
    }
    for (const auto &row : document) {
      // Each row is ["key", {"key": ..., "value": "<JSON text>", "is_deleted": ...}].
      if (!row.is_array() || row.size() != 2 || !row[0].is_string() || !row[1].is_object()) {
        continue;
      }
      const auto &key = row[0].get_ref<const std::string &>();
      const auto &record = row[1];
      const auto deleted = record.find("is_deleted");
      const auto text = record.find("value");
      if (!key.starts_with(collection_prefix) || (deleted != record.end() && *deleted == true) || text == record.end() || !text->is_string()) {
        continue;
      }
      const auto value = nlohmann::json::parse(text->get_ref<const std::string &>(), nullptr, false);
      if (!value.is_object()) {
        continue;
      }
      collection_t collection;
      collection.id = key.substr(collection_prefix.size());
      if (collection.id == "hidden") {
        continue;
      }
      if (const auto name = value.find("name"); name != value.end() && name->is_string()) {
        collection.name = trimmed(name->get<std::string>());
      }
      // The client localizes the favorites title instead of storing one.
      if (collection.name.empty() && collection.id == "favorite") {
        collection.name = "Favorites";
      }
      if (collection.name.empty()) {
        continue;
      }
      collection.app_ids = app_ids(value, "added");
      for (const auto removed : app_ids(value, "removed")) {
        std::erase(collection.app_ids, removed);
      }
      result.push_back(std::move(collection));
    }
    return result;
  }

  std::vector<collection_t> parse_legacy_categories(const std::string &contents) {
    const auto document = parse_vdf(contents);
    const vdf_node *apps = document.find("UserRoamingConfigStore");
    // Older clients wrote "UserLocalConfigStore" as the root of this file.
    apps = apps ? apps : document.find("UserLocalConfigStore");
    for (const auto *key : {"Software", "Valve", "Steam", "apps"}) {
      apps = apps ? apps->find(key) : nullptr;
    }
    std::map<std::string, collection_t> found;
    if (apps) {
      for (const auto &[id_text, app] : apps->children) {
        std::uint32_t id = 0;
        const auto parsed = std::from_chars(id_text.data(), id_text.data() + id_text.size(), id);
        const auto *tags = app.find("tags");
        if (parsed.ec != std::errc {} || parsed.ptr != id_text.data() + id_text.size() || id == 0 || !tags) {
          continue;
        }
        for (const auto &[index, tag] : tags->children) {
          (void) index;
          auto name = trimmed(tag.value);
          if (name.empty()) {
            continue;
          }
          if (name == "favorite") {
            name = "Favorites";
          }
          auto &collection = found[name];
          collection.id = "category:" + name;
          collection.name = name;
          collection.app_ids.push_back(id);
        }
      }
    }
    std::vector<collection_t> result;
    for (auto &[name, collection] : found) {
      (void) name;
      result.push_back(std::move(collection));
    }
    return result;
  }

  std::string most_recent_account(const std::string &login_users) {
    const auto document = parse_vdf(login_users);
    const auto *users = document.find("users");
    if (!users) {
      return {};
    }
    std::uint64_t newest_login = 0;
    std::string result;
    for (const auto &[id_text, user] : users->children) {
      std::uint64_t id = 0;
      const auto parsed = std::from_chars(id_text.data(), id_text.data() + id_text.size(), id);
      if (parsed.ec != std::errc {} || parsed.ptr != id_text.data() + id_text.size() || id <= steam_id64_base) {
        continue;
      }
      const auto account = std::to_string(id - steam_id64_base);
      // Steam has used both spellings of this key.
      for (const auto *key : {"MostRecent", "mostrecent"}) {
        if (const auto *recent = user.find(key); recent && recent->value == "1") {
          return account;
        }
      }
      std::uint64_t login = 0;
      if (const auto *timestamp = user.find("Timestamp")) {
        std::from_chars(timestamp->value.data(), timestamp->value.data() + timestamp->value.size(), login);
      }
      if (result.empty() || login > newest_login) {
        newest_login = login;
        result = account;
      }
    }
    return result;
  }

  std::vector<collection_t> read_collections(const fs::path &steam_root) {
    const auto userdata = steam_root / "userdata";
    std::string account;
    if (const auto login_users = read_text(steam_root / "config/loginusers.vdf")) {
      account = most_recent_account(*login_users);
    }
    std::error_code ec;
    if (account.empty() || !fs::is_directory(userdata / account, ec)) {
      // A single account is unambiguous without login history; with several,
      // guessing could publish another person's collections.
      account.clear();
      std::size_t accounts = 0;
      for (const auto &entry : fs::directory_iterator(userdata, ec)) {
        const auto name = entry.path().filename().string();
        if (entry.is_directory(ec) && name != "0" && name != "anonymous") {
          account = name;
          ++accounts;
        }
      }
      if (accounts != 1) {
        return {};
      }
    }
    const auto root = userdata / account;
    if (const auto cloud = read_text(root / "config/cloudstorage/cloud-storage-namespace-1.json")) {
      if (auto collections = parse_cloud_collections(*cloud); !collections.empty()) {
        return collections;
      }
    }
    if (const auto legacy = read_text(root / "7/remote/sharedconfig.vdf")) {
      return parse_legacy_categories(*legacy);
    }
    return {};
  }

  std::map<std::uint32_t, std::vector<std::string>> collections_by_app(const std::vector<collection_t> &collections) {
    std::map<std::uint32_t, std::set<std::string>> sorted;
    for (const auto &collection : collections) {
      for (const auto id : collection.app_ids) {
        sorted[id].insert(collection.name);
      }
    }
    std::map<std::uint32_t, std::vector<std::string>> result;
    for (const auto &[id, names] : sorted) {
      result.emplace(id, std::vector<std::string> {names.begin(), names.end()});
    }
    return result;
  }
}  // namespace platf::steam
