/** @file src/home_api.cpp */
#include "home_api.h"

#include "boost_process_shim.h"
#include "config.h"
#include "config_steam.h"
#include "config_xbox.h"
#include "home.h"
#include "home_catalog.h"
#include "home_surface.h"
#include "logging.h"
#include "nvhttp.h"
#include "platform/common.h"
#include "process.h"
#include "remote_session.h"
#include "steam_install.h"
#include "steam_integration.h"
#include "steam_sync_policy.h"
#include "xbox_provider.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdlib>
#include <mutex>
#include <set>

#ifdef _WIN32
  #include <windows.h>
#endif

using namespace std::literals;

namespace home::api {
  namespace {
    reply_t failure(int status, const char *code, const std::string &message) {
      return {status, {{"status", false}, {"code", code}, {"error", message}}};
    }

    std::string text(const nlohmann::json &input, const char *key) {
      return input.is_object() && input.contains(key) && input[key].is_string() ? input[key].get<std::string>() : std::string {};
    }

    struct action_t {
      const char *id;
      const char *label;
      const char *uri;  // Opened as the signed-in user; empty for a key press
    };

    // Fixed on purpose: callers pick an ID and can never supply a command.
    constexpr std::array actions {
#ifdef _WIN32
      action_t {"game_bar", "Xbox Game Bar", ""},
      action_t {"xbox_app", "Xbox app", "xbox:"},
      action_t {"steam", "Steam Big Picture", "steam://open/bigpicture"},
      action_t {"settings", "Windows settings", "ms-settings:"},
#else
      action_t {"steam", "Steam Big Picture", "steam://open/bigpicture"},
#endif
    };

    bool has_desktop() {
#ifdef __linux__
      // The machine host has no desktop and its broker only starts games.
      return !std::getenv("VIBEPOLLO_MACHINE_HOST");
#else
      return true;
#endif
    }

    bool allowed(const action_t &item) {
      return has_desktop() && (item.id != "steam"sv || config::steam.enabled) && (item.id != "xbox_app"sv || config::xbox.enabled);
    }

    // Hand a known URI to the program registered for it, as the signed-in user.
    bool open_uri(const std::string &uri) {
      if (uri.empty() || !has_desktop()) {
        return false;
      }
#ifdef _WIN32
      const auto command = "cmd /c start \"\" \"" + uri + '"';
#elif defined(__APPLE__)
      const auto command = "open \"" + uri + '"';
#else
      const auto command = "steam \"" + uri + '"';
#endif
      boost::filesystem::path working_dir;
      std::error_code ec;
      const bp::environment environment = bp::this_process::env();
      auto child = platf::run_command(false, true, command, working_dir, environment, nullptr, ec, nullptr);
      if (ec) {
        BOOST_LOG(warning) << "Could not open ["sv << uri << "]: "sv << ec.message();
        return false;
      }
      child.detach();
      return true;
    }

#ifdef _WIN32
    void press_game_bar() {
      std::array<INPUT, 4> keys {};
      const std::array<WORD, 4> codes {VK_LWIN, 'G', 'G', VK_LWIN};
      for (std::size_t i = 0; i < keys.size(); ++i) {
        keys[i].type = INPUT_KEYBOARD;
        keys[i].ki.wVk = codes[i];
        keys[i].ki.dwFlags = i < 2 ? 0 : KEYEVENTF_KEYUP;
      }
      SendInput(static_cast<UINT>(keys.size()), keys.data(), sizeof(INPUT));
    }
#endif

    nlohmann::json session_json(const caller_t &caller) {
      const auto guard = proc::proc.active_session_guard();
      const auto app = proc::proc.active_app_snapshot();
      const bool own = !caller.client_uuid || (!guard.client_uuid.empty() && guard.client_uuid == *caller.client_uuid);
      nlohmann::json result {
        {"active", guard.has_active_app},
        // Someone else's stream is reported as busy without saying what it is.
        {"yours", guard.has_active_app && own},
        {"home", guard.has_active_app && own && proc::proc.home_session()},
        {"app", nullptr}
      };
      if (guard.has_active_app && own && app) {
        result["app"] = {{"uuid", app->uuid}, {"name", app->name}, {"is_home", is_home(app->uuid)}};
      }
      return result;
    }

    std::optional<std::uint32_t> steam_id(const std::string &value) {
      std::uint32_t id = 0;
      const auto parsed = std::from_chars(value.data(), value.data() + value.size(), id);
      return parsed.ec == std::errc {} && parsed.ptr == value.data() + value.size() && id != 0 ? std::optional {id} : std::nullopt;
    }

    // Raises Home for the caller, turning a direct launch into a Home session.
    int go_home(const caller_t &caller) {
      const auto app = proc::proc.active_app_snapshot();
      if (app && is_home(app->uuid)) {
        const auto guard = proc::proc.active_session_guard();
        return caller.client_uuid && *caller.client_uuid != guard.client_uuid ? 403 : 0;
      }
      return nvhttp::switch_session_app(app_uuid, caller.client_uuid);
    }

    reply_t switch_reply(int result) {
      switch (result) {
        case 0:
          return {200, {{"status", true}}};
        case 403:
          return failure(403, "not_your_session", "Another device is streaming right now.");
        case 404:
          return failure(404, "unknown_app", "That game is no longer in the library.");
        case 409:
          return failure(409, "no_session", "Connect to the PC first, then pick a game.");
        case 503:
          return failure(503, "busy", "The PC is busy starting or stopping a stream. Try again in a moment.");
        default:
          return failure(500, "launch_failed", "The game could not be started. Check that it still runs on the PC.");
      }
    }
  }  // namespace

  nlohmann::json parse_body(const std::string &text) {
    auto result = nlohmann::json::parse(text, nullptr, false);
    return result.is_object() ? result : nlohmann::json::object();
  }

  reply_t session(const caller_t &caller) {
    return {200, session_json(caller)};
  }

  reply_t library(const caller_t &caller) {
    const auto entries = catalog::read_file(config::stream.file_apps);
    nlohmann::json body {
      {"version", version},
      {"home", {{"uuid", app_uuid}, {"available", surface::available()}}},
      {"session", session_json(caller)},
      {"apps", nlohmann::json::array()},
      {"collections", nlohmann::json::array()},
      {"actions", nlohmann::json::array()},
      {"install_providers", nlohmann::json::array()}
    };
    std::set<std::string> listed;
    for (const auto &app : proc::proc.get_apps()) {
      if (app.remote_monitor_profile || catalog::hidden(app.uuid)) {
        continue;
      }
      const auto found = entries.find(app.uuid);
      const auto details = found == entries.end() ? catalog::entry_t {} : found->second;
      listed.insert(app.uuid);
      body["apps"].push_back({
        {"uuid", app.uuid},
        {"id", app.id},
        {"name", app.name},
        {"source", details.source},
        {"collections", details.collections},
        {"cover_version", app.art_version},
        // These are chosen when the stream is set up, so switching to the game
        // inside a stream keeps the session's own values.
        {"needs_reconnect", catalog::needs_reconnect(app.config_overrides) || app.output_name_override.has_value() || app.virtual_display_mode_override.has_value()},
      });
    }
    for (const auto &[name, members] : catalog::group(entries, listed)) {
      body["collections"].push_back({{"name", name}, {"apps", members}});
    }
    for (const auto &item : actions) {
      if (allowed(item)) {
        body["actions"].push_back({{"id", item.id}, {"label", item.label}});
      }
    }
    if (has_desktop() && config::steam.enabled && platf::steam::available()) {
      body["install_providers"].push_back("steam");
    }
    if (config::xbox.enabled && platf::xbox::supported()) {
      body["install_providers"].push_back("xbox");
    }
    return {200, std::move(body)};
  }

  reply_t installable(const std::string &provider, const std::string &search) {
    auto games = nlohmann::json::array();
    if ((provider.empty() || provider == "steam") && config::steam.enabled && platf::steam::available()) {
      for (const auto &game : platf::steam::discover_catalog()) {
        if (game.installed || !platf::steam::sync::policy::is_importable(game, false) || !catalog::matches(game.name, search)) {
          continue;
        }
        const auto id = std::to_string(game.app_id);
        games.push_back({
          {"provider", "steam"},
          {"id", id},
          {"name", game.name},
          {"collections", config::steam.sync_collections ? game.collections : std::vector<std::string> {}},
          {"image_url", "https://cdn.cloudflare.steamstatic.com/steam/apps/" + id + "/library_600x900.jpg"},
        });
      }
    }
    if ((provider.empty() || provider == "xbox") && config::xbox.enabled && platf::xbox::supported()) {
      std::set<std::string> installed;
      for (const auto &game : platf::xbox::discover()) {
        installed.insert(game.package_family);
      }
      for (const auto &game : platf::xbox::catalog()) {
        if (!installed.contains(game.package_family) && catalog::matches(game.name, search)) {
          games.push_back({{"provider", "xbox"}, {"id", game.store_id}, {"name", game.name}, {"collections", nlohmann::json::array()}, {"image_url", game.image_url}});
        }
      }
    }
    std::stable_sort(games.begin(), games.end(), [](const auto &left, const auto &right) {
      return catalog::sort_key(left["name"].template get<std::string>()) < catalog::sort_key(right["name"].template get<std::string>());
    });
    return {200, {{"games", std::move(games)}}};
  }

  reply_t installs() {
    auto games = nlohmann::json::array();
    if (config::steam.enabled) {
      for (const auto &game : platf::steam::install_progress()) {
        if (game.state == platf::steam::install_state_e::installed) {
          continue;
        }
        const auto percent = game.percent();
        games.push_back({
          {"provider", "steam"},
          {"id", std::to_string(game.app_id)},
          {"name", game.name},
          {"state", platf::steam::install_state_name(game.state)},
          {"percent", percent ? nlohmann::json(*percent) : nlohmann::json(nullptr)},
          {"bytes_done", game.bytes_done},
          {"bytes_total", game.bytes_total},
        });
      }
    }
    return {200, {{"installs", std::move(games)}}};
  }

  reply_t install(const nlohmann::json &input) {
    const auto provider = text(input, "provider");
    const auto id = text(input, "id");
    std::string uri;
    if (provider == "steam" && config::steam.enabled) {
      if (const auto app_id = steam_id(id)) {
        uri = platf::steam::install_uri(*app_id);
      }
    } else if (provider == "xbox" && config::xbox.enabled && platf::xbox::supported()) {
      uri = platf::xbox::install_uri(id);
    } else {
      return failure(400, "unknown_provider", "Turn on that library in the host's settings first.");
    }
    if (uri.empty()) {
      return failure(400, "invalid_id", "That game cannot be installed from here.");
    }
    if (!open_uri(uri)) {
      return failure(503, "no_desktop", "Nobody is signed in on the PC, so the store could not be opened.");
    }
    surface::hide();
    // Both stores ask where to install before they download anything.
    return {202, {{"status", true}, {"confirm_on_host", true}}};
  }

  reply_t launch(const nlohmann::json &input, const caller_t &caller) {
    const auto uuid = text(input, "uuid");
    if (uuid.empty() || (catalog::hidden(uuid) && !is_home(uuid))) {
      return failure(404, "unknown_app", "That game is no longer in the library.");
    }
    return switch_reply(is_home(uuid) ? go_home(caller) : nvhttp::switch_session_app(uuid, caller.client_uuid));
  }

  reply_t control(const nlohmann::json &input, const caller_t &caller) {
    const auto action = text(input, "action");
    if (action != "show" && action != "hide" && action != "quit") {
      return failure(400, "unknown_action", "Unknown action.");
    }
    const auto guard = proc::proc.active_session_guard();
    if (!guard.has_active_app) {
      return switch_reply(409);
    }
    if (caller.client_uuid && *caller.client_uuid != guard.client_uuid) {
      return switch_reply(403);
    }
    if (action == "quit") {
      return switch_reply(go_home(caller));
    }
    if (action == "hide") {
      surface::hide();
      return switch_reply(0);
    }
    if (!surface::available()) {
      return failure(501, "home_unavailable", "Home needs Microsoft Edge, Chrome or Chromium on the PC.");
    }
    surface::show();
    return switch_reply(0);
  }

  reply_t action(const nlohmann::json &input, const caller_t &caller) {
    const auto id = text(input, "id");
    const auto item = std::ranges::find_if(actions, [&id](const auto &candidate) {
      return id == candidate.id && allowed(candidate);
    });
    if (item == actions.end()) {
      return failure(404, "unknown_action", "That action is not available on this PC.");
    }
    const auto guard = proc::proc.active_session_guard();
    if (caller.client_uuid && guard.has_active_app && *caller.client_uuid != guard.client_uuid) {
      return switch_reply(403);
    }
#ifdef _WIN32
    if (!*item->uri) {
      press_game_bar();
      return switch_reply(0);
    }
#endif
    if (!open_uri(item->uri)) {
      return failure(503, "no_desktop", "Nobody is signed in on the PC, so it could not be opened.");
    }
    surface::hide();
    return switch_reply(0);
  }
}  // namespace home::api
