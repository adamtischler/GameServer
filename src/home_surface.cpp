/** @file src/home_surface.cpp */
#include "home_surface.h"

#include "boost_process_shim.h"
#include "config.h"
#include "confighttp.h"
#include "file_handler.h"
#include "home.h"
#include "home_auth.h"
#include "logging.h"
#include "network.h"
#include "platform/common.h"
#include "process.h"
#include "rtsp.h"

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <mutex>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/sha.h>
#include <openssl/x509.h>
#include <optional>
#include <thread>

#ifdef _WIN32
  #include "platform/windows/misc.h"
  #include "platform/windows/utf_utils.h"
  #include "tools/playnite_launcher/focus_utils.h"

  #include <KnownFolders.h>
  #include <ShlObj.h>
#endif

namespace fs = std::filesystem;
using namespace std::literals;

namespace home::surface {
  namespace {
    std::string utf8(const fs::path &path) {
      const auto text = path.u8string();
      return {text.begin(), text.end()};
    }

    fs::path from_utf8(const std::string &text) {
      return fs::path {std::u8string {text.begin(), text.end()}};
    }

    bool is_file(const fs::path &path) {
      std::error_code ec;
      return fs::is_regular_file(path, ec);
    }

    std::optional<fs::path> find_browser() {
#ifdef __linux__
      if (std::getenv("VIBEPOLLO_MACHINE_HOST")) {
        // The machine host has no desktop of its own and its session broker
        // only starts games, so there is nowhere to open a page.
        return std::nullopt;
      }
#endif
      if (!settings.browser.empty()) {
        const auto path = from_utf8(settings.browser);
        return is_file(path) ? std::optional {path} : std::nullopt;
      }
#ifdef _WIN32
      for (const wchar_t *variable : {L"ProgramFiles(x86)", L"ProgramFiles"}) {
        const auto *root = _wgetenv(variable);
        for (const wchar_t *relative : {L"Microsoft\\Edge\\Application\\msedge.exe", L"Google\\Chrome\\Application\\chrome.exe"}) {
          if (root && is_file(fs::path {root} / relative)) {
            return fs::path {root} / relative;
          }
        }
      }
#elif defined(__APPLE__)
      for (const char *path : {"/Applications/Google Chrome.app/Contents/MacOS/Google Chrome", "/Applications/Microsoft Edge.app/Contents/MacOS/Microsoft Edge", "/Applications/Chromium.app/Contents/MacOS/Chromium"}) {
        if (is_file(path)) {
          return path;
        }
      }
#else
      for (const char *name : {"google-chrome-stable", "google-chrome", "chromium", "chromium-browser", "microsoft-edge-stable", "microsoft-edge", "brave-browser"}) {
        if (const auto path = bp::search_path(name); !path.empty()) {
          return path;
        }
      }
#endif
      return std::nullopt;
    }

    // Browser state is kept apart from the user's own profile, and readable
    // by the account that runs the browser.
    std::optional<fs::path> profile_directory() {
#ifdef _WIN32
      std::optional<fs::path> result;
      if (HANDLE token = platf::retrieve_users_token(false)) {
        PWSTR local = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, token, &local)) && local) {
          result = fs::path {local} / L"GameServer" / L"Home";
        }
        CoTaskMemFree(local);
        CloseHandle(token);
      }
      if (!result && !platf::is_running_as_system()) {
        if (const auto *local = _wgetenv(L"LOCALAPPDATA")) {
          result = fs::path {local} / L"GameServer" / L"Home";
        }
      }
      return result;
#else
      return platf::appdata() / "home-browser";
#endif
    }

    // base64(SHA-256(SubjectPublicKeyInfo)) of the web server's certificate.
    // Trusting exactly this key replaces the self-signed warning page without
    // turning certificate checks off.
    std::string certificate_pin() {
      const auto pem = file_handler::read_file(config::nvhttp.cert.c_str());
      const std::unique_ptr<BIO, decltype(&BIO_free)> bio {BIO_new_mem_buf(pem.data(), static_cast<int>(pem.size())), BIO_free};
      const std::unique_ptr<X509, decltype(&X509_free)> certificate {bio ? PEM_read_bio_X509(bio.get(), nullptr, nullptr, nullptr) : nullptr, X509_free};
      unsigned char *der = nullptr;
      const int size = certificate ? i2d_X509_PUBKEY(X509_get_X509_PUBKEY(certificate.get()), &der) : 0;
      if (size <= 0) {
        return {};
      }
      std::array<unsigned char, SHA256_DIGEST_LENGTH> digest {};
      SHA256(der, static_cast<std::size_t>(size), digest.data());
      OPENSSL_free(der);
      std::array<unsigned char, 64> encoded {};
      const int length = EVP_EncodeBlock(encoded.data(), digest.data(), static_cast<int>(digest.size()));
      return {encoded.begin(), encoded.begin() + length};
    }

    std::string quoted(const std::string &text) {
      return '"' + text + '"';
    }

    class window_t {
    public:
      void show() {
        {
          std::lock_guard lock {mutex_};
          ++request_;
          pending_ = true;
          if (!worker_.joinable()) {
            worker_ = std::thread {[this] { run(); }};
          }
        }
        changed_.notify_all();
      }

      void hide() {
        std::lock_guard lock {mutex_};
        pending_ = false;
        ++request_;
        visible_ = false;
#ifdef _WIN32
        // Minimized, the page keeps the user's place and comes back at once.
        // A game that starts takes the foreground from it anyway.
        if (const auto window = native_window()) {
          ShowWindow(window, SW_MINIMIZE);
        }
#else
        stop_browser();
#endif
      }

      void close() {
        std::thread finished;
        {
          std::lock_guard lock {mutex_};
          pending_ = false;
          ++request_;
          stopping_ = true;
          finished = std::move(worker_);
        }
        changed_.notify_all();
        if (finished.joinable()) {
          finished.join();
        }
        std::lock_guard lock {mutex_};
        stopping_ = false;
        visible_ = false;
        stop_browser();
        credentials().revoke();
      }

      ~window_t() {
        close();
      }

    private:
      void run() {
        std::unique_lock lock {mutex_};
        while (!stopping_) {
          changed_.wait(lock, [this] {
            return stopping_ || pending_;
          });
          if (stopping_) {
            return;
          }
          const auto request = request_;
          // Wait for the client to connect, so the window opens on the display
          // it will be streamed from and at that display's size.
          // Nothing announces the connection, so look for it regularly.
          const auto deadline = std::chrono::steady_clock::now() + 5s;
          const auto replaced = [this, request] {
            return stopping_ || request_ != request;
          };
          while (rtsp_stream::session_count_no_cleanup() == 0 && std::chrono::steady_clock::now() < deadline) {
            if (changed_.wait_for(lock, 100ms, replaced)) {
              break;
            }
          }
          if (replaced()) {
            continue;
          }
          pending_ = false;
          open();
        }
      }

      // The caller holds mutex_.
      void open() {
#ifdef _WIN32
        if (const auto window = native_window()) {
          ShowWindow(window, SW_RESTORE);
          if (playnite_launcher::focus::try_focus_hwnd(window)) {
            visible_ = true;
            return;
          }
        }
#else
        if (visible_ && browser_ && browser_.running()) {
          return;
        }
#endif
        stop_browser();
        const auto executable = find_browser();
        const auto profile = profile_directory();
        const auto pin = certificate_pin();
        if (!executable || !profile || pin.empty()) {
          BOOST_LOG(warning) << "Home cannot open: "sv << (!executable ? "no supported browser was found."sv : !profile ? "no user is signed in."sv : "the web certificate could not be read."sv);
          return;
        }
        const auto url = "https://localhost:"s + std::to_string(net::map_port(confighttp::PORT_HTTPS)) + "/v2/home#code=" + credentials().issue_code();
        const auto command = quoted(utf8(*executable)) + " --app=" + quoted(url) +
                             " --start-fullscreen --no-first-run --no-default-browser-check --disable-session-crashed-bubble"
                             " --user-data-dir=" + quoted(utf8(*profile)) +
                             " --ignore-certificate-errors-spki-list=" + pin;
        boost::filesystem::path working_dir;
        std::error_code ec;
        const bp::environment environment = bp::this_process::env();
        browser_ = platf::run_command(false, true, command, working_dir, environment, nullptr, ec, &group_);
        if (ec) {
          BOOST_LOG(warning) << "Home could not start the browser: "sv << ec.message();
          browser_ = bp::child();
          return;
        }
        BOOST_LOG(info) << "Home opened in ["sv << utf8(*executable) << ']';
        visible_ = true;
      }

      void stop_browser() {
        if (browser_) {
          proc::terminate_process_group(browser_, group_, 1s);
        }
        browser_ = bp::child();
        group_ = bp::group();
      }

#ifdef _WIN32
      HWND native_window() {
        if (!browser_ || !browser_.running()) {
          return nullptr;
        }
        return playnite_launcher::focus::find_main_window_for_pid(static_cast<DWORD>(browser_.id()));
      }
#endif

      std::mutex mutex_;
      std::condition_variable changed_;
      std::thread worker_;
      std::uint64_t request_ = 0;
      bool pending_ = false;
      bool stopping_ = false;
      bool visible_ = false;
      bp::child browser_;
      bp::group group_;
    };

    window_t &window() {
      static window_t value;
      return value;
    }
  }  // namespace

  bool available() {
    // Client lists ask for this on every refresh; an installed browser does
    // not come and go within seconds.
    static std::mutex mutex;
    static std::string checked_setting;
    static std::chrono::steady_clock::time_point checked_at {};
    static bool result = false;
    std::lock_guard lock {mutex};
    const auto now = std::chrono::steady_clock::now();
    if (checked_at == std::chrono::steady_clock::time_point {} || now - checked_at > 30s || checked_setting != settings.browser) {
      result = find_browser().has_value();
      checked_at = now;
      checked_setting = settings.browser;
    }
    return result;
  }

  void show() {
    window().show();
  }

  void hide() {
    window().hide();
  }

  void close() {
    window().close();
  }
}  // namespace home::surface
