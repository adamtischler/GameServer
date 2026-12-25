/** @file src/xbox_provider.cpp */
#include "xbox_provider.h"

#include "config.h"
#include "confighttp.h"
#include "file_handler.h"
#include "httpcommon.h"
#include "logging.h"
#include "platform/common.h"
#include "xbox_sync_policy.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <nlohmann/json.hpp>
#include <set>
#include <string>
#include <thread>

#ifdef _WIN32
  #include <windows.h>
#endif

namespace fs = std::filesystem;
using namespace std::literals;

namespace platf::xbox {
  namespace {
    constexpr auto poll_interval = 60s;
    constexpr auto catalog_lifetime = 24h;
    constexpr auto catalog_retry = 1h;
    constexpr std::size_t products_per_request = 20;

    // The list behind the Game Pass page for PC. Microsoft does not document
    // these addresses, so a failure only means no catalogue is shown.
    constexpr char catalog_ids_url[] = "https://catalog.gamepass.com/sigls/v2?id=fdd9e2a7-0fee-49f6-ad69-4354098401ff&language=en-us&market=US";
    constexpr char catalog_products_url[] = "https://displaycatalog.mp.microsoft.com/v7.0/products?market=US&languages=en-us&MS-CV=DGU1mcuYo0WMMp.1&bigIds=";

    std::string read_text(const fs::path &path) {
      std::ifstream input(path, std::ios::binary);
      return {std::istreambuf_iterator<char>(input), {}};
    }

    std::vector<fs::path> library_folders() {
      std::set<fs::path> result;
#ifdef _WIN32
      const auto drives = GetLogicalDrives();
      for (int index = 0; index < 26; ++index) {
        const std::wstring root {static_cast<wchar_t>(L'A' + index), L':', L'\\'};
        if (!(drives & (1u << index)) || GetDriveTypeW(root.c_str()) != DRIVE_FIXED) {
          continue;
        }
        result.insert(fs::path {root} / L"XboxGames");
        for (const auto &folder : parse_gaming_root(read_text(fs::path {root} / L".GamingRoot"))) {
          result.insert(fs::path {root} / folder);
        }
      }
#endif
      return {result.begin(), result.end()};
    }

    nlohmann::json to_json(const std::vector<game_t> &games) {
      auto result = nlohmann::json::array();
      for (const auto &game : games) {
        result.push_back({{"store_id", game.store_id}, {"name", game.name}, {"package_family", game.package_family}, {"image_url", game.image_url}});
      }
      return result;
    }

    std::vector<game_t> from_json(const nlohmann::json &json) {
      std::vector<game_t> result;
      if (!json.is_array()) {
        return result;
      }
      for (const auto &entry : json) {
        if (!entry.is_object()) {
          continue;
        }
        const auto text = [&entry](const char *key) {
          return entry.contains(key) && entry[key].is_string() ? entry[key].get<std::string>() : std::string {};
        };
        game_t game;
        game.store_id = text("store_id");
        game.name = text("name");
        game.package_family = text("package_family");
        game.image_url = text("image_url");
        if (valid_store_id(game.store_id) && !game.name.empty()) {
          result.push_back(std::move(game));
        }
      }
      return result;
    }

    class provider_t {
    public:
      void configure(const config::xbox_t &settings) {
        {
          std::lock_guard lock {mutex_};
          settings_ = settings;
          changed_ = true;
        }
        condition_.notify_all();
      }

      void start() {
        std::lock_guard lock {mutex_};
        if (!supported() || worker_.joinable()) {
          return;
        }
        stopping_ = false;
        worker_ = std::thread {[this] { run(); }};
      }

      void stop() {
        {
          std::lock_guard lock {mutex_};
          stopping_ = true;
        }
        condition_.notify_all();
        if (worker_.joinable()) {
          worker_.join();
        }
      }

      std::vector<game_t> catalog() {
        std::lock_guard lock {mutex_};
        return settings_.enabled && settings_.catalog ? catalog_ : std::vector<game_t> {};
      }

    private:
      void run() {
        load_catalog();
        std::unique_lock lock {mutex_};
        while (!stopping_) {
          changed_ = false;
          const auto settings = settings_;
          lock.unlock();
          if (settings.enabled) {
            try {
              if (settings.auto_sync) {
                sync_now(settings);
              }
              if (settings.catalog) {
                refresh_catalog();
              }
            } catch (const std::exception &error) {
              BOOST_LOG(warning) << "Xbox library refresh failed: "sv << error.what();
            }
          }
          lock.lock();
          condition_.wait_for(lock, poll_interval, [this] {
            return stopping_ || changed_;
          });
        }
      }

      static fs::path cache_file() {
        return platf::appdata() / "xbox-catalog.json";
      }

      void load_catalog() {
        std::error_code ec;
        const auto written = fs::last_write_time(cache_file(), ec);
        if (ec) {
          return;
        }
        const auto cached = from_json(nlohmann::json::parse(read_text(cache_file()), nullptr, false));
        const auto age = fs::file_time_type::clock::now() - written;
        std::lock_guard lock {mutex_};
        catalog_ = cached;
        if (!catalog_.empty() && age >= decltype(age)::zero() && age < catalog_lifetime) {
          next_catalog_ = std::chrono::steady_clock::now() + std::chrono::duration_cast<std::chrono::steady_clock::duration>(catalog_lifetime - age);
        }
      }

      std::string download(const std::string &url) {
        const auto file = platf::appdata() / "xbox-catalog.download";
        const auto name = file.string();
        const bool complete = http::download_file(url, name);
        auto text = complete ? read_text(file) : std::string {};
        std::error_code ec;
        fs::remove(file, ec);
        return text;
      }

      // Runs on the worker thread only.
      void refresh_catalog() {
        const auto now = std::chrono::steady_clock::now();
        if (now < next_catalog_) {
          return;
        }
        next_catalog_ = now + catalog_retry;
        const auto ids = parse_catalog_ids(download(catalog_ids_url));
        std::vector<game_t> games;
        for (std::size_t offset = 0; offset < ids.size(); offset += products_per_request) {
          {
            std::lock_guard lock {mutex_};
            if (stopping_) {
              return;
            }
          }
          std::string url = catalog_products_url;
          for (std::size_t i = offset; i < std::min(ids.size(), offset + products_per_request); ++i) {
            url += (i == offset ? "" : ",") + ids[i];
          }
          for (auto &game : parse_catalog_products(download(url))) {
            games.push_back(std::move(game));
          }
        }
        if (games.empty()) {
          BOOST_LOG(warning) << "The Game Pass list could not be downloaded; keeping the previous one."sv;
          return;
        }
        std::ranges::sort(games, {}, &game_t::name);
        file_handler::write_file(cache_file().string().c_str(), to_json(games).dump());
        next_catalog_ = now + catalog_lifetime;
        BOOST_LOG(info) << "Game Pass list updated with "sv << games.size() << " titles."sv;
        std::lock_guard lock {mutex_};
        catalog_ = std::move(games);
      }

      std::mutex mutex_;
      std::condition_variable condition_;
      std::thread worker_;
      config::xbox_t settings_;
      bool changed_ = false;
      bool stopping_ = false;
      std::vector<game_t> catalog_;
      std::chrono::steady_clock::time_point next_catalog_ {};
    };

    provider_t &provider() {
      static provider_t value;
      return value;
    }
  }  // namespace

  bool supported() {
#ifdef _WIN32
    return true;
#else
    return false;
#endif
  }

  std::vector<game_t> discover() {
    return scan_libraries(library_folders());
  }

  std::vector<game_t> catalog() {
    return provider().catalog();
  }

  void configure(const config::xbox_t &settings) {
    provider().configure(settings);
  }

  bool sync_now(const config::xbox_t &settings) {
    const auto games = discover();
    std::lock_guard lock {confighttp::apps_file_mutex()};
    const auto text = file_handler::read_file(config::stream.file_apps.c_str());
    if (text.empty()) {
      return false;
    }
    auto root = nlohmann::json::parse(text);
    if (!sync::policy::reconcile(root, games, settings.autosync_remove_uninstalled, settings.exclude_games_meta)) {
      return false;
    }
    if (!confighttp::refresh_client_apps_cache(root)) {
      throw std::runtime_error("the application list could not be saved");
    }
    return true;
  }

  void start() {
    provider().start();
  }

  void stop() {
    provider().stop();
  }
}  // namespace platf::xbox
