/** @file src/steam_install.cpp */
#include "steam_install.h"

#include "steam_integration.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <iterator>
#include <map>
#include <set>

namespace fs = std::filesystem;

namespace platf::steam {
  namespace {
    // Steam's EAppState bits, as written to StateFlags.
    constexpr std::uint64_t fully_installed = 4;
    constexpr std::uint64_t update_running = 256;
    constexpr std::uint64_t update_paused = 512;
    constexpr std::uint64_t update_started = 1024;
    constexpr std::uint64_t uninstalling = 2048;
    constexpr std::uint64_t downloading = 1048576;
    constexpr std::uint64_t staging = 2097152;
    constexpr std::uint64_t committing = 4194304;

    std::uint64_t number(const vdf_node &app, const char *key) {
      std::uint64_t result = 0;
      if (const auto *node = app.find(key)) {
        const auto &text = node->value;
        const auto parsed = std::from_chars(text.data(), text.data() + text.size(), result);
        if (parsed.ec != std::errc {} || parsed.ptr != text.data() + text.size()) {
          return 0;
        }
      }
      return result;
    }

    std::string read_text(const fs::path &path) {
      std::ifstream input(path, std::ios::binary);
      return {std::istreambuf_iterator<char>(input), {}};
    }

    fs::path steamapps(const fs::path &root) {
      return root.filename() == "steamapps" ? root : root / "steamapps";
    }
  }  // namespace

  std::string_view install_state_name(install_state_e state) {
    switch (state) {
      case install_state_e::queued:
        return "queued";
      case install_state_e::downloading:
        return "downloading";
      case install_state_e::paused:
        return "paused";
      case install_state_e::installing:
        return "installing";
      case install_state_e::installed:
        return "installed";
    }
    return "queued";
  }

  std::optional<int> install_progress_t::percent() const {
    if (state == install_state_e::installed) {
      return 100;
    }
    if (bytes_total == 0) {
      return std::nullopt;
    }
    return static_cast<int>(std::min<double>(99.0, 100.0 * static_cast<double>(bytes_done) / static_cast<double>(bytes_total)));
  }

  std::optional<install_progress_t> parse_install_progress(const std::string &manifest) {
    const auto document = parse_vdf(manifest);
    const auto *app = document.find("AppState");
    if (!app) {
      return std::nullopt;
    }
    const auto id = number(*app, "appid");
    const auto flags = number(*app, "StateFlags");
    if (id == 0 || id > UINT32_MAX || (flags & uninstalling)) {
      return std::nullopt;
    }
    install_progress_t result;
    result.app_id = static_cast<std::uint32_t>(id);
    if (const auto *name = app->find("name")) {
      result.name = name->value;
    }
    result.bytes_total = number(*app, "BytesToDownload");
    result.bytes_done = std::min(number(*app, "BytesDownloaded"), result.bytes_total);
    if (flags & fully_installed) {
      // An installed game that is also updating can still be launched or
      // replaced by Steam's own update dialog, so report it as installed.
      result.state = install_state_e::installed;
    } else if (flags & update_paused) {
      result.state = install_state_e::paused;
    } else if ((flags & (staging | committing)) || (result.bytes_total > 0 && result.bytes_done == result.bytes_total)) {
      result.state = install_state_e::installing;
    } else if (flags & (downloading | update_running | update_started)) {
      result.state = install_state_e::downloading;
    }
    return result;
  }

  std::vector<install_progress_t> install_progress(const std::vector<fs::path> &requested_roots) {
    std::set<fs::path> libraries;
    const auto add = [&libraries](const fs::path &root) {
      std::error_code ec;
      const auto path = fs::weakly_canonical(steamapps(root), ec);
      if (!ec && fs::is_directory(path, ec)) {
        libraries.insert(path);
      }
    };
    for (const auto &root : requested_roots.empty() ? default_library_roots() : requested_roots) {
      add(root);
      const auto document = parse_vdf(read_text(steamapps(root) / "libraryfolders.vdf"));
      if (const auto *folders = document.find("libraryfolders")) {
        for (const auto &[index, folder] : folders->children) {
          (void) index;
          if (const auto *path = folder.find("path")) {
            add(fs::path {path->value});
          } else if (!folder.value.empty() && fs::path {folder.value}.is_absolute()) {
            add(fs::path {folder.value});
          }
        }
      }
    }

    std::map<std::uint32_t, install_progress_t> found;
    for (const auto &library : libraries) {
      std::error_code ec;
      for (const auto &entry : fs::directory_iterator(library, ec)) {
        const auto name = entry.path().filename().string();
        if (!name.starts_with("appmanifest_") || entry.path().extension() != ".acf") {
          continue;
        }
        if (auto progress = parse_install_progress(read_text(entry.path()))) {
          // A half-moved game can leave a manifest in two libraries.
          auto [existing, inserted] = found.try_emplace(progress->app_id, *progress);
          if (!inserted && progress->state == install_state_e::installed) {
            existing->second = std::move(*progress);
          }
        }
      }
    }
    std::vector<install_progress_t> result;
    for (auto &[id, progress] : found) {
      (void) id;
      result.push_back(std::move(progress));
    }
    return result;
  }

  std::string install_uri(std::uint32_t app_id) {
    return app_id == 0 ? std::string {} : "steam://install/" + std::to_string(app_id);
  }
}  // namespace platf::steam
