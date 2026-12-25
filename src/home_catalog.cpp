/** @file src/home_catalog.cpp */
#include "home_catalog.h"

#include "home.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>

namespace home::catalog {
  namespace {
    constexpr std::size_t max_collections = 64;
    constexpr std::size_t max_name_bytes = 100;

    std::string text(const nlohmann::json &app, const char *key) {
      return app.is_object() && app.contains(key) && app[key].is_string() ? app[key].get<std::string>() : std::string {};
    }

    std::string trim(const std::string &value) {
      const auto first = value.find_first_not_of(" \t\r\n");
      return first == std::string::npos ? std::string {} : value.substr(first, value.find_last_not_of(" \t\r\n") - first + 1);
    }

    bool contains(const std::vector<std::string> &names, const std::string &name) {
      return std::any_of(names.begin(), names.end(), [key = sort_key(name)](const auto &other) {
        return sort_key(other) == key;
      });
    }

    void append(std::vector<std::string> &result, const nlohmann::json &app, const char *key) {
      if (!app.is_object() || !app.contains(key) || !app[key].is_array()) {
        return;
      }
      for (const auto &item : app[key]) {
        if (item.is_string()) {
          if (auto name = trim(item.get<std::string>()); !name.empty() && !contains(result, name)) {
            result.push_back(std::move(name));
          }
        }
      }
    }
  }  // namespace

  std::vector<std::string> collections(const nlohmann::json &app) {
    std::vector<std::string> result;
    append(result, app, "collections");
    append(result, app, "steam-collections");
    return result;
  }

  std::map<std::string, entry_t> read(const nlohmann::json &root) {
    std::map<std::string, entry_t> result;
    if (!root.is_object() || !root.contains("apps") || !root["apps"].is_array()) {
      return result;
    }
    for (const auto &app : root["apps"]) {
      const auto uuid = text(app, "uuid");
      if (uuid.empty()) {
        continue;
      }
      entry_t entry;
      entry.source = !text(app, "steam-id").empty()  ? "steam" :
                     !text(app, "xbox-id").empty()   ? "xbox" :
                     !text(app, "lutris-id").empty() ? "lutris" :
                     !text(app, "playnite-id").empty() ? "playnite" :
                                                         "custom";
      entry.collections = collections(app);
      result.insert_or_assign(uuid, std::move(entry));
    }
    return result;
  }

  std::map<std::string, entry_t> read_file(const std::string &path) {
    std::ifstream input(path, std::ios::binary);
    const std::string contents {std::istreambuf_iterator<char>(input), {}};
    return read(nlohmann::json::parse(contents, nullptr, false));
  }

  std::map<std::string, std::vector<std::string>> group(const std::map<std::string, entry_t> &entries, const std::set<std::string> &listed) {
    std::map<std::string, std::vector<std::string>> result;
    std::map<std::string, std::string> spelling;
    for (const auto &[uuid, entry] : entries) {
      if (!listed.contains(uuid)) {
        continue;
      }
      for (const auto &name : entry.collections) {
        const auto &shown = spelling.try_emplace(sort_key(name), name).first->second;
        result[shown].push_back(uuid);
      }
    }
    return result;
  }

  bool assign(nlohmann::json &app, const nlohmann::json &names) {
    if (!app.is_object() || !names.is_array() || names.size() > max_collections) {
      return false;
    }
    std::vector<std::string> mirrored;
    append(mirrored, app, "steam-collections");
    std::vector<std::string> result;
    for (const auto &item : names) {
      if (!item.is_string()) {
        return false;
      }
      auto name = trim(item.get<std::string>());
      if (name.empty() || name.size() > max_name_bytes) {
        return false;
      }
      if (!contains(result, name) && !contains(mirrored, name)) {
        result.push_back(std::move(name));
      }
    }
    if (result.empty()) {
      app.erase("collections");
    } else {
      app["collections"] = result;
    }
    return true;
  }

  bool hidden(std::string_view uuid) {
    // Home itself, "Remote Input" and "Terminate" (see process.cpp).
    return is_home(uuid) || uuid == "8CB5C136-DA67-4F99-B4A1-F9CD35005CF4" || uuid == "E16CBE1B-295D-4632-9A76-EC4180C857D3";
  }

  bool needs_reconnect(const std::unordered_map<std::string, std::string> &overrides) {
    return !overrides.empty();
  }

  std::string sort_key(const std::string &name) {
    std::string result = name;
    std::transform(result.begin(), result.end(), result.begin(), [](unsigned char c) {
      return static_cast<char>(std::tolower(c));
    });
    return result;
  }

  bool matches(const std::string &name, const std::string &search) {
    return search.empty() || sort_key(name).find(sort_key(search)) != std::string::npos;
  }
}  // namespace home::catalog
