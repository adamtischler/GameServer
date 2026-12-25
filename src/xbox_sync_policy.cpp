/** @file src/xbox_sync_policy.cpp */
#include "xbox_sync_policy.h"

#include "remote_monitor_profile_policy.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <openssl/sha.h>
#include <unordered_map>
#include <unordered_set>

namespace platf::xbox::sync::policy {
  namespace {
    std::string lower(std::string value) {
      std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
      });
      return value;
    }

    std::string text(const nlohmann::json &app, const char *key) {
      return app.is_object() && app.contains(key) && app[key].is_string() ? app[key].get<std::string>() : std::string {};
    }

    std::string utf8(const std::filesystem::path &path) {
      const auto value = path.generic_u8string();
      return {value.begin(), value.end()};
    }

    bool excluded(const std::string &id, const std::string &name, const std::vector<config::id_name_t> &entries) {
      return std::any_of(entries.begin(), entries.end(), [&](const auto &entry) {
        return entry.id.empty() ? !entry.name.empty() && lower(entry.name) == lower(name) : lower(entry.id) == lower(id);
      });
    }

    void update(nlohmann::json &app, const game_t &game) {
      app["name"] = game.name;
      app["uuid"] = canonical_app_uuid(game.package_family);
      app["xbox-id"] = game.package_family;
      app["xbox-managed"] = "auto";
      app["xbox-install-dir"] = utf8(game.install_dir);
      if (game.store_id.empty()) {
        app.erase("xbox-store-id");
      } else {
        app["xbox-store-id"] = game.store_id;
      }
      app["cmd"] = launch_command(game);
      app["auto-detach"] = true;
      app["wait-all"] = false;
      if (text(app, "image-path").empty() || text(app, "image-path") == text(app, "xbox-image-path")) {
        // Only replace artwork this sync chose itself, not a cover the user picked.
        const auto image = game.image_path.empty() ? std::string {"./assets/box.png"} : utf8(game.image_path);
        app["image-path"] = image;
        app["xbox-image-path"] = image;
      }
    }
  }  // namespace

  std::string canonical_app_uuid(const std::string &package_family) {
    const auto key = "gameserver:xbox:" + lower(package_family);
    std::array<unsigned char, SHA256_DIGEST_LENGTH> digest {};
    SHA256(reinterpret_cast<const unsigned char *>(key.data()), key.size(), digest.data());
    digest[6] = (digest[6] & 0x0f) | 0x50;
    digest[8] = (digest[8] & 0x3f) | 0x80;
    constexpr char hex[] = "0123456789abcdef";
    std::string result;
    for (int i = 0; i < 16; ++i) {
      if (i == 4 || i == 6 || i == 8 || i == 10) {
        result.push_back('-');
      }
      result.push_back(hex[digest[i] >> 4]);
      result.push_back(hex[digest[i] & 15]);
    }
    return result;
  }

  bool reconcile(nlohmann::json &root, const std::vector<game_t> &games, bool remove_uninstalled, const std::vector<config::id_name_t> &exclusions) {
    if (!root.contains("apps") || !root["apps"].is_array()) {
      root["apps"] = nlohmann::json::array();
    }
    auto &apps = root["apps"];
    std::unordered_map<std::string, const game_t *> wanted;
    for (const auto &game : games) {
      if (game.installed && !launch_command(game).empty() && !excluded(game.package_family, game.name, exclusions)) {
        wanted.emplace(lower(game.package_family), &game);
      }
    }

    bool changed = false;
    std::unordered_set<std::string> present;
    for (auto it = apps.begin(); it != apps.end();) {
      const auto id = lower(text(*it, "xbox-id"));
      if (id.empty() || remote_session::marked_monitor_profile(*it)) {
        ++it;
        continue;
      }
      if (text(*it, "xbox-managed") != "auto") {
        // The user's own entry for this game takes the place of a synced one.
        present.insert(id);
        ++it;
        continue;
      }
      const auto game = wanted.find(id);
      const bool drop = present.contains(id) || excluded(id, text(*it, "name"), exclusions) || (game == wanted.end() && remove_uninstalled);
      if (drop) {
        it = apps.erase(it);
        changed = true;
        continue;
      }
      if (game != wanted.end()) {
        const auto before = *it;
        update(*it, *game->second);
        changed = changed || before != *it;
      }
      present.insert(id);
      ++it;
    }
    for (const auto &game : games) {
      const auto id = lower(game.package_family);
      if (wanted.contains(id) && present.insert(id).second) {
        nlohmann::json app = nlohmann::json::object();
        update(app, game);
        apps.push_back(std::move(app));
        changed = true;
      }
    }
    return changed;
  }
}  // namespace platf::xbox::sync::policy
