/** @file src/platform/windows/xbox_integration.cpp
 * Reads the signed-in user's package repository from the registry (works from the SYSTEM service
 * and from a host running as the user), then each package's AppxManifest.xml and
 * MicrosoftGame.config.
 */
#include "xbox_integration.h"

#include "src/logging.h"
#include "src/platform/windows/misc.h"

// clang-format off
#include <windows.h>
#include <sddl.h>
#include <shlwapi.h>
// clang-format on

#include <algorithm>
#include <boost/property_tree/ptree.hpp>
#include <boost/property_tree/xml_parser.hpp>
#include <cctype>
#include <fstream>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

namespace platf::xbox {
  namespace {
    namespace fs = std::filesystem;
    using boost::property_tree::ptree;

    constexpr const wchar_t *repository_key =
      L"\\Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\AppModel\\Repository\\Packages";

    std::wstring user_sid() {
      HANDLE token = nullptr;
      if (is_running_as_system()) {
        token = retrieve_users_token(false);
      } else {
        OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token);
      }
      if (!token) return {};
      DWORD size = 0;
      GetTokenInformation(token, TokenUser, nullptr, 0, &size);
      std::vector<BYTE> buffer(size);
      const auto ok = size > 0 && GetTokenInformation(token, TokenUser, buffer.data(), size, &size);
      CloseHandle(token);
      if (!ok) return {};
      LPWSTR text = nullptr;
      if (!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER *>(buffer.data())->User.Sid, &text)) return {};
      std::wstring sid {text};
      LocalFree(text);
      return sid;
    }

    std::optional<HKEY> open_repository() {
      const auto sid = user_sid();
      if (sid.empty()) return std::nullopt;
      HKEY key = nullptr;
      if (RegOpenKeyExW(HKEY_USERS, (sid + repository_key).c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS) {
        return std::nullopt;
      }
      return key;
    }

    std::wstring read_string(HKEY key, const std::wstring &subkey, const wchar_t *value) {
      DWORD bytes = 0;
      if (RegGetValueW(key, subkey.c_str(), value, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, nullptr, &bytes) !=
            ERROR_SUCCESS ||
          bytes == 0) {
        return {};
      }
      std::wstring text(bytes / sizeof(wchar_t), L'\0');
      if (RegGetValueW(key, subkey.c_str(), value, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, text.data(),
                       &bytes) != ERROR_SUCCESS) {
        return {};
      }
      text.resize(wcsnlen(text.c_str(), text.size()));
      return text;
    }

    struct package_entry_t {
      std::string full_name;
      std::string registry_display_name;
      fs::path root;
    };

    std::vector<package_entry_t> repository_packages() {
      std::vector<package_entry_t> result;
      const auto key = open_repository();
      if (!key) return result;
      for (DWORD index = 0;; ++index) {
        wchar_t name[512];
        DWORD length = static_cast<DWORD>(std::size(name));
        const auto status = RegEnumKeyExW(*key, index, name, &length, nullptr, nullptr, nullptr, nullptr);
        if (status == ERROR_NO_MORE_ITEMS) break;
        if (status != ERROR_SUCCESS) continue;
        const std::wstring subkey {name, length};
        const auto root = read_string(*key, subkey, L"PackageRootFolder");
        if (root.empty()) continue;
        result.push_back({to_utf8(subkey), to_utf8(read_string(*key, subkey, L"DisplayName")), fs::path {root}});
      }
      RegCloseKey(*key);
      return result;
    }

    // "<Name>_<Version>_<Arch>_<ResourceId>_<PublisherId>" -> "<Name>_<PublisherId>".
    std::string family_of(const std::string &full_name) {
      const auto first = full_name.find('_');
      const auto last = full_name.rfind('_');
      if (first == std::string::npos || last == first) return full_name;
      return full_name.substr(0, first) + full_name.substr(last);
    }

    std::vector<unsigned> version_of(const std::string &full_name) {
      std::vector<unsigned> parts;
      const auto first = full_name.find('_');
      if (first == std::string::npos) return parts;
      const auto end = full_name.find('_', first + 1);
      std::stringstream stream {full_name.substr(first + 1, end - first - 1)};
      for (std::string part; std::getline(stream, part, '.');) {
        try {
          parts.push_back(static_cast<unsigned>(std::stoul(part)));
        } catch (...) {
          parts.push_back(0);
        }
      }
      return parts;
    }

    std::optional<ptree> read_xml(const fs::path &file) {
      std::ifstream input {file, std::ios::binary};
      if (!input) return std::nullopt;
      std::string text {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
      if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
          static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF) {
        text.erase(0, 3);
      }
      try {
        ptree tree;
        std::istringstream stream {text};
        boost::property_tree::read_xml(stream, tree, boost::property_tree::xml_parser::no_comments);
        return tree;
      } catch (...) {
        return std::nullopt;
      }
    }

    std::string local_name(const std::string &name) {
      const auto colon = name.find(':');
      return colon == std::string::npos ? name : name.substr(colon + 1);
    }

    const ptree *child(const ptree &parent, const std::string &name) {
      for (const auto &[key, value] : parent) {
        if (local_name(key) == name) return &value;
      }
      return nullptr;
    }

    std::vector<const ptree *> children(const ptree &parent, const std::string &name) {
      std::vector<const ptree *> result;
      for (const auto &[key, value] : parent) {
        if (local_name(key) == name) result.push_back(&value);
      }
      return result;
    }

    std::string attribute(const ptree *node, const std::string &name) {
      if (!node) return {};
      const auto attributes = node->get_child_optional("<xmlattr>");
      if (!attributes) return {};
      for (const auto &[key, value] : *attributes) {
        if (local_name(key) == name) return value.data();
      }
      return {};
    }

    std::string trim(std::string value) {
      const auto first = value.find_first_not_of(" \t\r\n");
      if (first == std::string::npos) return {};
      const auto last = value.find_last_not_of(" \t\r\n");
      return value.substr(first, last - first + 1);
    }

    // Store titles carry trademark symbols ("Call of Duty® Black Ops 6"); library names read better without.
    std::string clean_name(std::string value) {
      for (const std::string mark : {"\xC2\xAE", "\xE2\x84\xA2", "\xC2\xA9"}) {
        for (auto at = value.find(mark); at != std::string::npos; at = value.find(mark)) value.erase(at, mark.size());
      }
      std::string collapsed;
      bool space = false;
      for (const char character : value) {
        if (character == ' ') {
          if (!space) collapsed.push_back(character);
          space = true;
        } else {
          collapsed.push_back(character);
          space = false;
        }
      }
      return trim(collapsed);
    }

    bool literal(const std::string &value) {
      return !value.empty() && value.rfind("ms-resource:", 0) != 0 && value.rfind("@{", 0) != 0;
    }

    std::string resolve_indirect(const std::string &value) {
      if (value.rfind("@{", 0) != 0) return {};
      wchar_t buffer[512] {};
      if (FAILED(SHLoadIndirectString(from_utf8(value).c_str(), buffer, static_cast<UINT>(std::size(buffer)), nullptr))) {
        return {};
      }
      return to_utf8(buffer);
    }

    // Manifests name a tile as "Assets\Logo.png" while the files on disk carry scale qualifiers
    // ("Logo.scale-200.png"). Returns the largest PNG that matches.
    fs::path resolve_asset(const fs::path &root, const std::string &relative) {
      if (relative.empty()) return {};
      std::error_code error;
      const auto path = root / fs::path {from_utf8(relative)};
      if (path.extension() != L".png" && path.extension() != L".PNG") return {};
      if (fs::is_regular_file(path, error)) return path;
      const auto directory = path.parent_path();
      const auto stem = path.stem().wstring() + L".";
      fs::path best;
      std::uintmax_t best_size = 0;
      for (fs::directory_iterator it {directory, error}, end; !error && it != end; it.increment(error)) {
        const auto name = it->path().filename().wstring();
        if (name.rfind(stem, 0) != 0 || it->path().extension() != path.extension()) continue;
        if (name.find(L"contrast-") != std::wstring::npos) continue;
        const auto size = fs::file_size(it->path(), error);
        if (!error && size > best_size) {
          best = it->path();
          best_size = size;
        }
      }
      return best;
    }

    void add_games(const package_entry_t &package, std::vector<game_t> &games) {
      const auto manifest = read_xml(package.root / L"AppxManifest.xml");
      const auto config = read_xml(package.root / L"MicrosoftGame.config");
      if (!manifest || !config) return;
      const auto *package_node = child(*manifest, "Package");
      const auto *game_node = child(*config, "Game");
      if (!package_node || !game_node) return;

      const auto *shell = child(*game_node, "ShellVisuals");
      std::string title_id;
      if (const auto *title = child(*game_node, "TitleId")) title_id = trim(title->data());

      std::string base_name = clean_name(package.registry_display_name);
      if (!literal(base_name)) base_name = clean_name(resolve_indirect(package.registry_display_name));
      if (!literal(base_name)) base_name = clean_name(attribute(shell, "DefaultDisplayName"));
      if (!literal(base_name)) {
        const auto *properties = child(*package_node, "Properties");
        const auto *display = properties ? child(*properties, "DisplayName") : nullptr;
        base_name = display ? clean_name(display->data()) : std::string {};
      }
      if (!literal(base_name)) base_name = attribute(child(*package_node, "Identity"), "Name");

      const auto *applications = child(*package_node, "Applications");
      if (!applications) return;
      std::vector<std::pair<const ptree *, const ptree *>> visible;
      for (const auto *application : children(*applications, "Application")) {
        const auto *visuals = child(*application, "VisualElements");
        if (attribute(visuals, "AppListEntry") == "none") continue;
        if (attribute(application, "Id").empty()) continue;
        visible.emplace_back(application, visuals);
      }

      if (visible.empty()) return;

      // One library entry per game, like the Xbox app shows. Some packages expose several Start menu
      // apps (Black Ops 2: campaign, multiplayer, zombies); the game's own executable list names the
      // main one first, and the manifest order is the fallback.
      auto chosen = visible.front();
      if (const auto *list = child(*game_node, "ExecutableList")) {
        const auto executables = children(*list, "Executable");
        if (!executables.empty()) {
          const auto main_id = attribute(executables.front(), "Id");
          const auto match = std::find_if(visible.begin(), visible.end(), [&](const auto &entry) {
            return !main_id.empty() && attribute(entry.first, "Id") == main_id;
          });
          if (match != visible.end()) chosen = *match;
        }
      }
      const auto &[application, visuals] = chosen;

      game_t game;
      game.app_id = attribute(application, "Id");
      game.package_family = family_of(package.full_name);
      game.aumid = game.package_family + "!" + game.app_id;
      game.package_full_name = package.full_name;
      game.title_id = title_id;
      game.install_dir = package.root;
      game.name = base_name;
      const auto *tile = visuals ? child(*visuals, "DefaultTile") : nullptr;
      for (const auto &candidate : {attribute(shell, "Square480x480Logo"), attribute(tile, "Square310x310Logo"),
                                    attribute(visuals, "Square150x150Logo"), attribute(shell, "Square150x150Logo")}) {
        game.logo_path = resolve_asset(package.root, candidate);
        if (!game.logo_path.empty()) break;
      }
      games.push_back(std::move(game));
    }
  }  // namespace

  bool available() {
    const auto key = open_repository();
    if (!key) return false;
    RegCloseKey(*key);
    return true;
  }

  std::vector<game_t> discover() {
    // The repository can briefly hold two versions of a package during an update; keep the newest
    // one that is still on disk.
    std::map<std::string, package_entry_t> newest;
    std::error_code error;
    for (auto &package : repository_packages()) {
      if (!fs::is_regular_file(package.root / L"MicrosoftGame.config", error)) continue;
      const auto family = family_of(package.full_name);
      const auto existing = newest.find(family);
      if (existing == newest.end() || version_of(package.full_name) > version_of(existing->second.full_name)) {
        newest[family] = std::move(package);
      }
    }
    std::vector<game_t> games;
    for (const auto &[family, package] : newest) {
      try {
        add_games(package, games);
      } catch (const std::exception &failure) {
        BOOST_LOG(warning) << "Xbox: skipped package " << package.full_name << ": " << failure.what();
      }
    }
    std::sort(games.begin(), games.end(), [](const auto &left, const auto &right) {
      return left.name < right.name;
    });
    return games;
  }

  void prepare_artwork(std::vector<game_t> &games, const fs::path &appdata) {
    std::error_code error;
    const auto directory = appdata / "covers" / "xbox";
    fs::create_directories(directory, error);
    for (auto &game : games) {
      if (game.logo_path.empty()) continue;
      auto safe = game.aumid;
      std::replace_if(safe.begin(), safe.end(), [](char character) {
        return !(std::isalnum(static_cast<unsigned char>(character)) || character == '.' || character == '-');
      }, '_');
      const auto target = directory / (safe + ".png");
      error.clear();
      const auto source_size = fs::file_size(game.logo_path, error);
      if (error) {
        game.logo_path.clear();
        continue;
      }
      const auto target_size = fs::file_size(target, error);
      if (error || target_size != source_size) {
        error.clear();
        fs::copy_file(game.logo_path, target, fs::copy_options::overwrite_existing, error);
      }
      game.logo_path = error ? fs::path {} : target;
    }
  }
}  // namespace platf::xbox
