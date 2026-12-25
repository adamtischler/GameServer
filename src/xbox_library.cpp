/** @file src/xbox_library.cpp */
#include "xbox_library.h"

#include <algorithm>
#include <array>
#include <boost/property_tree/ptree.hpp>
#include <boost/property_tree/xml_parser.hpp>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <map>
#include <nlohmann/json.hpp>
#include <openssl/sha.h>
#include <sstream>

namespace fs = std::filesystem;
namespace pt = boost::property_tree;

namespace platf::xbox {
  namespace {
    constexpr std::size_t max_config_bytes = 1024 * 1024;

    // Minimal UTF-8 -> UTF-16LE. Invalid input yields an empty string, which
    // makes the caller drop the game instead of hashing a wrong identity.
    std::string utf16le(const std::string &text) {
      std::string result;
      const auto unit = [&result](std::uint32_t value) {
        result.push_back(static_cast<char>(value & 0xff));
        result.push_back(static_cast<char>((value >> 8) & 0xff));
      };
      for (std::size_t i = 0; i < text.size();) {
        const auto lead = static_cast<unsigned char>(text[i]);
        const std::size_t extra = lead < 0x80 ? 0 : (lead >> 5) == 6 ? 1 : (lead >> 4) == 14 ? 2 : (lead >> 3) == 30 ? 3 : 4;
        if (extra == 4 || i + extra >= text.size()) {
          return {};
        }
        std::uint32_t point = extra == 0 ? lead : lead & (0x3f >> extra);
        for (std::size_t n = 1; n <= extra; ++n) {
          const auto next = static_cast<unsigned char>(text[i + n]);
          if ((next & 0xc0) != 0x80) {
            return {};
          }
          point = (point << 6) | (next & 0x3f);
        }
        if (point > 0xffff) {
          point -= 0x10000;
          unit(0xd800 + (point >> 10));
          unit(0xdc00 + (point & 0x3ff));
        } else {
          unit(point);
        }
        i += extra + 1;
      }
      return result;
    }

    bool safe_token(std::string_view text, std::string_view punctuation) {
      return !text.empty() && text.size() <= 256 && std::all_of(text.begin(), text.end(), [punctuation](unsigned char c) {
        return (c < 0x80 && std::isalnum(c)) || punctuation.find(static_cast<char>(c)) != std::string_view::npos;
      });
    }

    std::string attribute(const pt::ptree &node, const char *name) {
      return node.get<std::string>(std::string {"<xmlattr>."} + name, "");
    }

    std::string lower(std::string value) {
      std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
      });
      return value;
    }

    bool resource_reference(const std::string &value) {
      return lower(value).starts_with("ms-resource:");
    }

    // A manifest path is relative and uses backslashes.
    fs::path artwork(const fs::path &content_dir, std::string relative) {
      std::replace(relative.begin(), relative.end(), '\\', '/');
      const fs::path path {std::u8string {relative.begin(), relative.end()}};
      if (relative.empty() || path.is_absolute() || path.has_root_name() || lower(path.extension().string()) != ".png" ||
          std::any_of(path.begin(), path.end(), [](const fs::path &part) {
            return part == "..";
          })) {
        return {};
      }
      std::error_code ec;
      auto file = content_dir / path;
      return fs::is_regular_file(file, ec) ? file : fs::path {};
    }
  }  // namespace

  std::string package_family_name(const std::string &name, const std::string &publisher) {
    const auto wide = utf16le(publisher);
    if (!safe_token(name, ".-") || wide.empty()) {
      return {};
    }
    std::array<unsigned char, SHA256_DIGEST_LENGTH> digest {};
    SHA256(reinterpret_cast<const unsigned char *>(wide.data()), wide.size(), digest.data());
    // The publisher ID is the first 64 bits, zero padded to 65, in base 32.
    constexpr std::string_view alphabet = "0123456789abcdefghjkmnpqrstvwxyz";
    std::string id;
    for (int group = 0; group < 13; ++group) {
      int value = 0;
      for (int bit = group * 5; bit < group * 5 + 5; ++bit) {
        value = (value << 1) | (bit < 64 ? (digest[bit / 8] >> (7 - bit % 8)) & 1 : 0);
      }
      id.push_back(alphabet[value]);
    }
    return name + "_" + id;
  }

  std::vector<fs::path> parse_gaming_root(std::string_view contents) {
    std::vector<fs::path> result;
    if (contents.size() < 8 || contents.substr(0, 4) != "RGBX") {
      return result;
    }
    std::uint32_t count = 0;
    for (int i = 3; i >= 0; --i) {
      count = (count << 8) | static_cast<unsigned char>(contents[4 + i]);
    }
    std::u16string current;
    for (std::size_t i = 8; i + 1 < contents.size() && result.size() < std::min<std::uint32_t>(count, 64); i += 2) {
      const auto unit = static_cast<char16_t>(static_cast<unsigned char>(contents[i]) | (static_cast<unsigned char>(contents[i + 1]) << 8));
      if (unit != 0) {
        current.push_back(unit == u'\\' ? u'/' : unit);
        continue;
      }
      while (!current.empty() && current.front() == u'/') {
        current.erase(current.begin());
      }
      try {
        const fs::path path {current};
        if (!current.empty() && !path.has_root_name() && std::none_of(path.begin(), path.end(), [](const fs::path &part) {
              return part == "..";
            })) {
          result.push_back(path);
        }
      } catch (const std::exception &) {
        // Unpaired surrogates cannot name a folder.
      }
      current.clear();
    }
    return result;
  }

  std::optional<game_t> parse_game_config(const std::string &xml, const fs::path &content_dir) {
    pt::ptree document;
    try {
      std::istringstream input {xml};
      pt::read_xml(input, document, pt::xml_parser::trim_whitespace);
    } catch (const pt::ptree_error &) {
      return std::nullopt;
    }
    const auto game = document.get_child_optional("Game");
    const auto identity = game ? game->get_child_optional("Identity") : boost::none;
    if (!identity) {
      return std::nullopt;
    }
    game_t result;
    result.installed = true;
    result.install_dir = content_dir;
    result.package_family = package_family_name(attribute(*identity, "Name"), attribute(*identity, "Publisher"));
    if (result.package_family.empty()) {
      return std::nullopt;
    }

    std::string display_name;
    if (const auto executables = game->get_child_optional("ExecutableList")) {
      for (const auto &[tag, executable] : *executables) {
        const auto family = lower(attribute(executable, "TargetDeviceFamily"));
        if (tag != "Executable" || (!family.empty() && family != "pc")) {
          continue;
        }
        // The Id may be left out when the package has a single executable.
        const auto id = attribute(executable, "Id");
        result.application_id = id.empty() ? "Game" : id;
        display_name = attribute(executable, "OverrideDisplayName");
        break;
      }
    }
    if (!safe_token(result.application_id, ".")) {
      return std::nullopt;
    }

    if (const auto visuals = game->get_child_optional("ShellVisuals")) {
      if (display_name.empty() || resource_reference(display_name)) {
        display_name = attribute(*visuals, "DefaultDisplayName");
      }
      for (const char *logo : {"Square480x480Logo", "Square150x150Logo", "StoreLogo"}) {
        if (result.image_path = artwork(content_dir, attribute(*visuals, logo)); !result.image_path.empty()) {
          break;
        }
      }
    }
    if (display_name.empty() || resource_reference(display_name)) {
      // <library>/<Game title>/Content
      const auto folder = content_dir.filename() == "Content" ? content_dir.parent_path().filename() : content_dir.filename();
      const auto text = folder.u8string();
      display_name.assign(text.begin(), text.end());
    }
    result.name = display_name;
    if (const auto store_id = game->get<std::string>("StoreId", ""); valid_store_id(store_id)) {
      result.store_id = store_id;
    }
    return result.name.empty() ? std::nullopt : std::optional {result};
  }

  std::vector<game_t> scan_libraries(const std::vector<fs::path> &libraries) {
    std::map<std::string, game_t> found;
    for (const auto &library : libraries) {
      std::error_code ec;
      for (fs::directory_iterator entry {library, fs::directory_options::skip_permission_denied, ec}, end; !ec && entry != end; entry.increment(ec)) {
        const auto content = entry->path() / "Content";
        const auto config = content / "MicrosoftGame.config";
        std::error_code size_error;
        const auto size = fs::file_size(config, size_error);
        if (size_error || size > max_config_bytes) {
          continue;
        }
        std::ifstream input(config, std::ios::binary);
        const std::string xml {std::istreambuf_iterator<char>(input), {}};
        if (auto game = parse_game_config(xml, content)) {
          found.try_emplace(game->package_family, std::move(*game));
        }
      }
    }
    std::vector<game_t> result;
    for (auto &[family, game] : found) {
      (void) family;
      result.push_back(std::move(game));
    }
    return result;
  }

  bool valid_store_id(std::string_view id) {
    return id.size() == 12 && std::all_of(id.begin(), id.end(), [](char c) {
      return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
    });
  }

  std::string launch_command(const game_t &game) {
    if (!safe_token(game.package_family, ".-_") || !safe_token(game.application_id, ".")) {
      return {};
    }
    return "explorer.exe shell:AppsFolder\\" + game.package_family + "!" + game.application_id;
  }

  std::string install_uri(std::string_view store_id) {
    return valid_store_id(store_id) ? "msxbox://game/?productId=" + std::string {store_id} : std::string {};
  }

  std::vector<std::string> parse_catalog_ids(const std::string &json) {
    std::vector<std::string> result;
    const auto document = nlohmann::json::parse(json, nullptr, false);
    if (!document.is_array()) {
      return result;
    }
    for (const auto &entry : document) {
      // The first entry describes the list itself and has no "id".
      if (entry.is_object() && entry.contains("id") && entry["id"].is_string()) {
        auto id = entry["id"].get<std::string>();
        if (valid_store_id(id) && std::find(result.begin(), result.end(), id) == result.end()) {
          result.push_back(std::move(id));
        }
      }
    }
    return result;
  }

  std::vector<game_t> parse_catalog_products(const std::string &json) {
    std::vector<game_t> result;
    const auto text = [](const nlohmann::json &node, const char *key) {
      return node.is_object() && node.contains(key) && node[key].is_string() ? node[key].get<std::string>() : std::string {};
    };
    const auto document = nlohmann::json::parse(json, nullptr, false);
    if (!document.is_object() || !document.contains("Products") || !document["Products"].is_array()) {
      return result;
    }
    for (const auto &product : document["Products"]) {
      game_t game;
      game.store_id = text(product, "ProductId");
      if (!valid_store_id(game.store_id) || !product.contains("LocalizedProperties") || !product["LocalizedProperties"].is_array() || product["LocalizedProperties"].empty()) {
        continue;
      }
      const auto &localized = product["LocalizedProperties"][0];
      game.name = text(localized, "ProductTitle");
      if (product.contains("Properties")) {
        game.package_family = text(product["Properties"], "PackageFamilyName");
      }
      if (localized.is_object() && localized.contains("Images") && localized["Images"].is_array()) {
        for (const auto &image : localized["Images"]) {
          const auto uri = text(image, "Uri");
          const auto purpose = text(image, "ImagePurpose");
          if (uri.starts_with("//") && (purpose == "Poster" || (purpose == "BoxArt" && game.image_url.empty()))) {
            game.image_url = "https:" + uri + "?w=300&h=450";
          }
        }
      }
      if (!game.name.empty()) {
        result.push_back(std::move(game));
      }
    }
    return result;
  }
}  // namespace platf::xbox
