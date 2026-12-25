/**
 * @file src/steam_install.h
 * @brief Start Steam installs and report their progress from local manifests.
 */
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace platf::steam {
  enum class install_state_e {
    queued,
    downloading,
    paused,
    installing,
    installed
  };

  std::string_view install_state_name(install_state_e state);

  struct install_progress_t {
    std::uint32_t app_id = 0;
    std::string name;
    install_state_e state = install_state_e::queued;
    std::uint64_t bytes_total = 0;
    std::uint64_t bytes_done = 0;

    // 0-100, or empty while Steam has not published a size yet.
    std::optional<int> percent() const;
  };

  // Interpret one appmanifest_<id>.acf document.
  std::optional<install_progress_t> parse_install_progress(const std::string &manifest);

  // Every game with a manifest in any Steam library, finished or not. A
  // downloading game may not have an install folder yet, so this deliberately
  // does not share discover()'s "folder exists" requirement.
  std::vector<install_progress_t> install_progress(const std::vector<std::filesystem::path> &roots = {});

  // steam://install/<id>. Steam asks the user to confirm drive and size.
  std::string install_uri(std::uint32_t app_id);
}  // namespace platf::steam
