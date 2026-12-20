/** @file src/xbox_sync_policy.cpp */
#include "xbox_sync_policy.h"

#include "remote_monitor_profile_policy.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <unordered_map>
#include <unordered_set>

namespace platf::xbox::sync::policy {
  namespace {
    constexpr std::uint64_t fnv_offset = 14695981039346656037ULL;
    constexpr std::uint64_t fnv_prime = 1099511628211ULL;

    std::uint64_t fnv1a(std::uint64_t hash, const std::string &value) {
      for (const unsigned char character : value) {
        hash ^= character;
        hash *= fnv_prime;
      }
      // Separator so ("ab","c") and ("a","bc") differ.
      hash ^= 0xffU;
      hash *= fnv_prime;
      return hash;
    }

    std::string lower(std::string value) {
      std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
      });
      return value;
    }

    nlohmann::json &apps(nlohmann::json &root) {
      if (!root.contains("apps") || !root["apps"].is_array()) root["apps"] = nlohmann::json::array();
      return root["apps"];
    }

    std::string id_of(const nlohmann::json &app) {
      if (app.contains("xbox-aumid") && app["xbox-aumid"].is_string()) return app["xbox-aumid"].get<std::string>();
      return {};
    }

    bool matches(const config::id_name_t &entry, const std::string &aumid, const std::string &family,
                 const std::string &name) {
      if (!entry.id.empty()) return lower(entry.id) == lower(aumid) || lower(entry.id) == lower(family);
      return !entry.name.empty() && lower(entry.name) == lower(name);
    }

    void set_or_erase(nlohmann::json &app, const char *key, const std::string &value) {
      if (value.empty()) app.erase(key);
      else app[key] = value;
    }

    void update(nlohmann::json &app, const game_t &game) {
      app["name"] = game.name.empty() ? game.package_family : game.name;
      app["uuid"] = canonical_app_uuid(game.aumid);
      app["xbox-aumid"] = game.aumid;
      app["xbox-managed"] = "auto";
      set_or_erase(app, "xbox-family", game.package_family);
      set_or_erase(app, "xbox-title-id", game.title_id);
      set_or_erase(app, "xbox-directory", game.install_dir.generic_string());
      app["cmd"] = launch_command(game.aumid);
      // The launcher exits at once while the game keeps running.
      app["auto-detach"] = true;
      app["wait-all"] = false;
      // Cover art the user picked stays; only the placeholder or a tile this sync copied is replaced.
      const auto current = app.contains("image-path") && app["image-path"].is_string() ?
                             app["image-path"].get<std::string>() :
                             std::string {};
      const bool ours = current.empty() || current == "./assets/box.png" ||
                        current.find("covers/xbox/") != std::string::npos;
      if (ours) {
        app["image-path"] = game.logo_path.empty() ? std::string {"./assets/box.png"} : game.logo_path.generic_string();
      }
    }
  }  // namespace

  std::string canonical_app_uuid(const std::string &aumid) {
    const auto hash = fnv1a(fnv_offset, lower(aumid));
    char buffer[40] {};
    // "58424f58" is ASCII "XBOX"; version 5 and variant bits keep it a well-formed UUID.
    std::snprintf(buffer, sizeof(buffer), "58424f58-%04x-5000-8000-%012llx",
                  static_cast<unsigned>((hash >> 48) & 0xffffU),
                  static_cast<unsigned long long>(hash & 0xffffffffffffULL));
    return buffer;
  }

  std::string launch_command(const std::string &aumid) {
    return "cmd /c start \"\" \"shell:AppsFolder\\" + aumid + "\"";
  }

  bool is_excluded(const game_t &game, const std::vector<config::id_name_t> &exclusions) {
    return std::any_of(exclusions.begin(), exclusions.end(), [&](const auto &entry) {
      return matches(entry, game.aumid, game.package_family, game.name);
    });
  }

  std::vector<game_t> filter_games(const std::vector<game_t> &games,
                                   const std::vector<config::id_name_t> &exclusions) {
    std::vector<game_t> result;
    for (const auto &game : games) {
      if (!game.aumid.empty() && !is_excluded(game, exclusions)) result.push_back(game);
    }
    return result;
  }

  std::uint64_t source_fingerprint(const std::vector<game_t> &games) {
    std::uint64_t hash = fnv_offset;
    for (const auto &game : games) {
      hash = fnv1a(hash, game.aumid);
      hash = fnv1a(hash, game.package_full_name);
      hash = fnv1a(hash, game.name);
      hash = fnv1a(hash, game.logo_path.generic_string());
    }
    return hash;
  }

  bool reconcile(nlohmann::json &root, const std::vector<game_t> &input_games, bool remove_uninstalled,
                 const std::vector<config::id_name_t> &exclusions) {
    auto &entries = apps(root);
    bool changed = false;
    const auto games = filter_games(input_games, exclusions);
    std::unordered_map<std::string, const game_t *> by_id;
    for (const auto &game : games) by_id.emplace(lower(game.aumid), &game);

    std::unordered_set<std::string> seen;
    for (auto iterator = entries.begin(); iterator != entries.end();) {
      auto &app = *iterator;
      // Explicit Monitor profiles keep their identity and configuration.
      if (remote_session::marked_monitor_profile(app)) {
        ++iterator;
        continue;
      }
      const auto id = lower(id_of(app));
      // Entries the user added by hand are never touched.
      if (id.empty() || app.value("xbox-managed", std::string {}) != "auto") {
        ++iterator;
        continue;
      }
      const auto name = app.value("name", std::string {});
      const auto family = app.value("xbox-family", std::string {});
      const bool excluded = std::any_of(exclusions.begin(), exclusions.end(), [&](const auto &entry) {
        return matches(entry, id, family, name);
      });
      const auto found = by_id.find(id);
      if (excluded || seen.contains(id)) {
        iterator = entries.erase(iterator);
        changed = true;
      } else if (found != by_id.end()) {
        const auto before = app;
        update(app, *found->second);
        seen.insert(id);
        changed = changed || before != app;
        ++iterator;
      } else if (remove_uninstalled) {
        iterator = entries.erase(iterator);
        changed = true;
      } else {
        seen.insert(id);
        ++iterator;
      }
    }

    for (const auto &game : games) {
      const auto id = lower(game.aumid);
      if (seen.contains(id)) continue;
      // A hand-made entry for the same game wins; do not add a duplicate next to it.
      const auto existing = std::find_if(entries.begin(), entries.end(), [&](const auto &app) {
        return lower(id_of(app)) == id;
      });
      if (existing != entries.end()) continue;
      nlohmann::json app;
      update(app, game);
      entries.push_back(std::move(app));
      seen.insert(id);
      changed = true;
    }
    return changed;
  }
}  // namespace platf::xbox::sync::policy
