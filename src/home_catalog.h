/**
 * @file src/home_catalog.h
 * @brief Library details that Home shows but a stream does not need.
 */
#pragma once

#include <map>
#include <nlohmann/json.hpp>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace home::catalog {
  struct entry_t {
    std::string source = "custom";  // steam, xbox, lutris, playnite or custom
    std::vector<std::string> collections;  // The user's own and mirrored ones
  };

  // Collections of one apps.json entry: the user's own first, then the ones a
  // library sync mirrors. Names that differ only in case are the same one.
  std::vector<std::string> collections(const nlohmann::json &app);
  std::map<std::string, entry_t> read(const nlohmann::json &root);
  std::map<std::string, entry_t> read_file(const std::string &path);
  // Collection name -> member UUIDs, limited to the given applications.
  std::map<std::string, std::vector<std::string>> group(const std::map<std::string, entry_t> &entries, const std::set<std::string> &listed);

  // Replace the user's own collections of an entry. Names are trimmed and
  // de-duplicated; ones the library sync already provides are not stored twice.
  // Returns false when the input is not a list of usable names.
  bool assign(nlohmann::json &app, const nlohmann::json &names);

  // Built-in entries that are session controls rather than things to open.
  bool hidden(std::string_view uuid);
  // Per-game settings that only apply when a stream is set up.
  bool needs_reconnect(const std::unordered_map<std::string, std::string> &overrides);
  std::string sort_key(const std::string &name);
  bool matches(const std::string &name, const std::string &search);
}  // namespace home::catalog
