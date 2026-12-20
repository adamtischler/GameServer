/** @file src/confighttp_xbox.cpp
 * Web API for the Xbox app (Microsoft Store / PC Game Pass) library source. Windows only.
 */
#include "config.h"
#include "config_xbox.h"
#include "confighttp.h"
#include "platform/windows/xbox_integration.h"
#include "xbox_auto_sync.h"
#include "xbox_sync_policy.h"

#include <algorithm>
#include <fstream>
#include <nlohmann/json.hpp>
#include <Simple-Web-Server/server_https.hpp>

namespace confighttp {
  using resp_https_t = std::shared_ptr<typename SimpleWeb::ServerBase<SimpleWeb::HTTPS>::Response>;
  using req_https_t = std::shared_ptr<typename SimpleWeb::ServerBase<SimpleWeb::HTTPS>::Request>;
  bool authenticate(resp_https_t response, req_https_t request);
  bool check_content_type(resp_https_t response, req_https_t request, const std::string_view &content_type);
  void send_response(resp_https_t response, const nlohmann::json &output_tree);
  void bad_request(resp_https_t response, req_https_t request, const std::string &error_message = "Bad Request");

  namespace {
    constexpr std::size_t maximum_logo_bytes = 8 * 1024 * 1024;

    nlohmann::json exclusions_json() {
      auto out = nlohmann::json::array();
      for (const auto &entry : config::xbox.exclude_games_meta) out.push_back({{"id", entry.id}, {"name", entry.name}});
      return out;
    }

    nlohmann::json game_json(const platf::xbox::game_t &game) {
      return {
        {"aumid", game.aumid},
        {"id", game.aumid},
        {"uuid", platf::xbox::sync::policy::canonical_app_uuid(game.aumid)},
        {"package_family", game.package_family},
        {"package_full_name", game.package_full_name},
        {"app_id", game.app_id},
        {"name", game.name},
        {"title_id", game.title_id},
        {"install_dir", game.install_dir.generic_string()},
        {"has_logo", !game.logo_path.empty()},
        {"excluded", platf::xbox::sync::policy::is_excluded(game, config::xbox.exclude_games_meta)},
      };
    }

    platf::xbox::autosync::settings_t current_settings() {
      return {
        .enabled = config::xbox.enabled,
        .auto_sync = config::xbox.auto_sync,
        .remove_uninstalled = config::xbox.autosync_remove_uninstalled,
        .exclusions = config::xbox.exclude_games_meta,
      };
    }
  }  // namespace

  void getXboxStatus(resp_https_t response, req_https_t request) {
    if (!authenticate(response, request)) return;
    try {
      const auto available = platf::xbox::available();
      const auto games = available ? platf::xbox::discover() : std::vector<platf::xbox::game_t> {};
      const auto included = platf::xbox::sync::policy::filter_games(games, config::xbox.exclude_games_meta);
      send_response(response, {
                                {"status", true},
                                {"provider", "xbox"},
                                {"available", available},
                                {"enabled", config::xbox.enabled},
                                {"auto_sync", config::xbox.auto_sync},
                                {"autosync_remove_uninstalled", config::xbox.autosync_remove_uninstalled},
                                {"game_count", games.size()},
                                {"importable_game_count", included.size()},
                                {"excluded_game_count", games.size() - included.size()},
                                {"exclude_games", exclusions_json()},
                              });
    } catch (const std::exception &error) {
      bad_request(response, request, error.what());
    }
  }

  void getXboxGames(resp_https_t response, req_https_t request) {
    if (!authenticate(response, request)) return;
    try {
      nlohmann::json out {{"status", true}, {"enabled", config::xbox.enabled}, {"games", nlohmann::json::array()}};
      for (const auto &game : platf::xbox::discover()) out["games"].push_back(game_json(game));
      send_response(response, out);
    } catch (const std::exception &error) {
      bad_request(response, request, error.what());
    }
  }

  void postXboxForceSync(resp_https_t response, req_https_t request) {
    if (!check_content_type(response, request, "application/json") || !authenticate(response, request)) return;
    if (!config::xbox.enabled) {
      bad_request(response, request, "Xbox integration is disabled");
      return;
    }
    try {
      if (!platf::xbox::available()) {
        bad_request(response, request, "No signed-in Windows user, so Xbox games cannot be listed");
        return;
      }
      const auto changed = platf::xbox::autosync::sync_now(current_settings());
      const auto games = platf::xbox::discover();
      const auto included = platf::xbox::sync::policy::filter_games(games, config::xbox.exclude_games_meta);
      send_response(response, {{"status", true}, {"changed", changed}, {"game_count", games.size()},
                               {"importable_game_count", included.size()}});
    } catch (const std::exception &error) {
      bad_request(response, request, error.what());
    }
  }

  // The package tile for a discovered game, for listing games that are not in the library yet.
  void getXboxLogo(resp_https_t response, req_https_t request) {
    if (!authenticate(response, request)) return;
    try {
      const auto query = request->parse_query_string();
      const auto requested = query.find("aumid");
      if (requested == query.end()) {
        bad_request(response, request, "aumid is required");
        return;
      }
      const auto games = platf::xbox::discover();
      const auto game = std::find_if(games.begin(), games.end(), [&](const auto &item) {
        return item.aumid == requested->second;
      });
      if (game == games.end() || game->logo_path.empty()) {
        response->write(SimpleWeb::StatusCode::client_error_not_found, "Logo not found");
        return;
      }
      std::ifstream file {game->logo_path, std::ios::binary | std::ios::ate};
      const auto size = file ? static_cast<std::size_t>(file.tellg()) : 0;
      if (size < 8 || size > maximum_logo_bytes) {
        response->write(SimpleWeb::StatusCode::client_error_not_found, "Logo not found");
        return;
      }
      std::string bytes(size, '\0');
      file.seekg(0);
      file.read(bytes.data(), static_cast<std::streamsize>(size));
      if (bytes.compare(0, 8, "\x89PNG\r\n\x1a\n", 8) != 0) {
        response->write(SimpleWeb::StatusCode::client_error_not_found, "Logo not found");
        return;
      }
      SimpleWeb::CaseInsensitiveMultimap headers;
      headers.emplace("Content-Type", "image/png");
      headers.emplace("Cache-Control", "private, max-age=3600");
      headers.emplace("X-Frame-Options", "DENY");
      headers.emplace("Content-Security-Policy", "frame-ancestors 'none';");
      response->write(SimpleWeb::StatusCode::success_ok, bytes, headers);
    } catch (const std::exception &error) {
      bad_request(response, request, error.what());
    }
  }
}  // namespace confighttp
