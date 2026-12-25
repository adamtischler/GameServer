/**
 * @file src/confighttp_home.cpp
 * @brief Web UI port adapter for the Home page, plus Xbox and collection settings.
 */
#include "config.h"
#include "config_xbox.h"
#include "confighttp.h"
#include "file_handler.h"
#include "home_api.h"
#include "home_auth.h"
#include "home_catalog.h"
#include "logging.h"
#include "network.h"
#include "platform/common.h"
#include "xbox_provider.h"

#include <algorithm>
#include <functional>
#include <nlohmann/json.hpp>
#include <Simple-Web-Server/server_https.hpp>
#include <string>

namespace confighttp {
  using resp_https_t = std::shared_ptr<typename SimpleWeb::ServerBase<SimpleWeb::HTTPS>::Response>;
  using req_https_t = std::shared_ptr<typename SimpleWeb::ServerBase<SimpleWeb::HTTPS>::Request>;
  bool authenticate(resp_https_t response, req_https_t request);
  bool check_content_type(resp_https_t response, req_https_t request, const std::string_view &contentType);
  void send_response(resp_https_t response, const nlohmann::json &output_tree);
  void bad_request(resp_https_t response, req_https_t request, const std::string &error_message = "Bad Request");
  bool validate_csrf_token(const resp_https_t &response, const req_https_t &request, const std::string &client_id);
  std::string get_client_id(const req_https_t &request);

  namespace {
    void write(const resp_https_t &response, const home::api::reply_t &reply) {
      const SimpleWeb::CaseInsensitiveMultimap headers {
        {"Content-Type", "application/json"},
        {"Cache-Control", "no-store"},
        {"X-Frame-Options", "DENY"},
        {"Content-Security-Policy", "frame-ancestors 'none';"}
      };
      response->write(static_cast<SimpleWeb::StatusCode>(reply.status), reply.body.dump(), headers);
    }

    // The Home window runs on this machine, so its credentials are worthless
    // anywhere else.
    bool from_this_machine(const req_https_t &request) {
      const auto remote = request->remote_endpoint().address();
      return net::from_address(net::addr_to_normalized_string(remote)) == net::PC || remote == request->local_endpoint().address();
    }
  }  // namespace

  // The Home page proves itself with its own header, which a cross-site form or
  // image cannot send. Everyone else needs the usual web login.
  bool authenticate_home(resp_https_t response, req_https_t request) {
    if (const auto header = request->header.find("X-GameServer-Home"); header != request->header.end()) {
      if (from_this_machine(request) && home::credentials().authorized(header->second)) {
        return true;
      }
      write(response, {401, {{"status", false}, {"code", "signed_out"}, {"error", "This Home window has expired. Reopen Home."}}});
      return false;
    }
    if (request->method != "GET" && !validate_csrf_token(response, request, get_client_id(request))) {
      return false;
    }
    return authenticate(response, request);
  }

  void postHomeSession(resp_https_t response, req_https_t request) {
    const auto input = home::api::parse_body(request->content.string());
    const auto code = input.contains("code") && input["code"].is_string() ? input["code"].get<std::string>() : std::string {};
    const auto token = from_this_machine(request) ? home::credentials().redeem(code) : std::nullopt;
    if (!token) {
      write(response, {401, {{"status", false}, {"code", "signed_out"}, {"error", "This Home window has expired. Reopen Home."}}});
      return;
    }
    write(response, {200, {{"status", true}, {"token", *token}}});
  }

  void runHome(resp_https_t response, req_https_t request, const std::function<home::api::reply_t(const nlohmann::json &)> &run) {
    try {
      write(response, run(home::api::parse_body(request->content.string())));
    } catch (const std::exception &e) {
      BOOST_LOG(error) << "Home request failed: " << e.what();
      write(response, {500, {{"status", false}, {"code", "internal"}, {"error", "Something went wrong on the PC."}}});
    }
  }

  void getXboxStatus(resp_https_t response, req_https_t request) {
    if (!authenticate(response, request)) {
      return;
    }
    nlohmann::json out {
      {"status", true},
      {"supported", platf::xbox::supported()},
      {"enabled", config::xbox.enabled},
      {"auto_sync", config::xbox.auto_sync},
      {"autosync_remove_uninstalled", config::xbox.autosync_remove_uninstalled},
      {"catalog", config::xbox.catalog},
      {"catalog_count", platf::xbox::catalog().size()},
      {"games", nlohmann::json::array()}
    };
    for (const auto &game : platf::xbox::discover()) {
      const bool excluded = std::ranges::any_of(config::xbox.exclude_games_meta, [&game](const auto &item) {
        return item.id.empty() ? item.name == game.name : item.id == game.package_family;
      });
      out["games"].push_back({{"id", game.package_family}, {"name", game.name}, {"store_id", game.store_id}, {"excluded", excluded}});
    }
    send_response(response, out);
  }

  void postXboxForceSync(resp_https_t response, req_https_t request) {
    if (!check_content_type(response, request, "application/json") || !authenticate(response, request)) {
      return;
    }
    if (!platf::xbox::supported() || !config::xbox.enabled) {
      bad_request(response, request, "Turn on Xbox games first. They are available on Windows hosts.");
      return;
    }
    try {
      const auto changed = platf::xbox::sync_now(config::xbox);
      send_response(response, {{"status", true}, {"changed", changed}});
    } catch (const std::exception &error) {
      bad_request(response, request, error.what());
    }
  }

  // {"apps": {"<uuid>": ["Racing", "Co-op"]}} replaces the user's own
  // collections of each listed application in one save.
  void postAppCollections(resp_https_t response, req_https_t request) {
    if (!check_content_type(response, request, "application/json") || !authenticate(response, request)) {
      return;
    }
    const auto input = home::api::parse_body(request->content.string());
    if (!input.contains("apps") || !input["apps"].is_object() || input["apps"].empty()) {
      bad_request(response, request, "Choose at least one application");
      return;
    }
    try {
      std::lock_guard lock {apps_file_mutex()};
      auto root = nlohmann::json::parse(file_handler::read_file(config::stream.file_apps.c_str()));
      std::size_t matched = 0;
      for (auto &app : root.at("apps")) {
        const auto uuid = app.is_object() && app.contains("uuid") && app["uuid"].is_string() ? app["uuid"].get<std::string>() : std::string {};
        if (uuid.empty() || !input["apps"].contains(uuid)) {
          continue;
        }
        if (!home::catalog::assign(app, input["apps"][uuid])) {
          bad_request(response, request, "Collection names must be between 1 and 100 characters");
          return;
        }
        ++matched;
      }
      if (matched != input["apps"].size()) {
        bad_request(response, request, "One of the applications no longer exists. Reload and try again.");
        return;
      }
      if (!refresh_client_apps_cache(root)) {
        bad_request(response, request, "Unable to save applications");
        return;
      }
      send_response(response, {{"status", true}});
    } catch (const std::exception &error) {
      bad_request(response, request, error.what());
    }
  }
}  // namespace confighttp
