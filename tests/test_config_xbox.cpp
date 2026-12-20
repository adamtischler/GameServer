#include "src/config_xbox.h"

#include <gtest/gtest.h>

TEST(XboxConfig, DefaultsKeepAutoSyncOffUntilTurnedOn) {
  std::unordered_map<std::string, std::string> vars;
  const auto result = config::parse_xbox(vars);
  EXPECT_FALSE(result.auto_sync);
  EXPECT_TRUE(result.autosync_remove_uninstalled);
  EXPECT_TRUE(result.exclude_games_meta.empty());
}

TEST(XboxConfig, ParsesFlagsAndJsonExclusions) {
  std::unordered_map<std::string, std::string> vars {
    {"xbox_enabled", "on"}, {"xbox_auto_sync", "true"}, {"xbox_autosync_remove_uninstalled", "off"},
    {"xbox_exclude_games", R"([{"id":"Fam_1!Game","name":"Example"},{"name":"Legacy"},"Other!App"])"},
  };
  const auto result = config::parse_xbox(vars);
#if defined(_WIN32)
  EXPECT_TRUE(result.enabled);
  EXPECT_TRUE(result.auto_sync);
#else
  EXPECT_FALSE(result.enabled);
  EXPECT_FALSE(result.auto_sync);
#endif
  EXPECT_FALSE(result.autosync_remove_uninstalled);
  ASSERT_EQ(result.exclude_games_meta.size(), 3U);
  EXPECT_EQ(result.exclude_games_meta[0].id, "Fam_1!Game");
  EXPECT_EQ(result.exclude_games_meta[1].name, "Legacy");
  EXPECT_EQ(result.exclude_games_meta[2].id, "Other!App");
  EXPECT_TRUE(vars.empty());
}

TEST(XboxConfig, AcceptsCommaSeparatedExclusions) {
  std::unordered_map<std::string, std::string> vars {{"xbox_exclude_games", " A!x , B!y ,, "}};
  const auto result = config::parse_xbox(vars);
  ASSERT_EQ(result.exclude_games_meta.size(), 2U);
  EXPECT_EQ(result.exclude_games_meta[0].id, "A!x");
  EXPECT_EQ(result.exclude_games_meta[1].id, "B!y");
}

TEST(XboxConfig, NonWindowsPolicyDisablesProvider) {
  config::xbox_t value;
  value.auto_sync = true;
  EXPECT_FALSE(config::normalize_xbox_policy(value, false).enabled);
  EXPECT_FALSE(config::normalize_xbox_policy(value, false).auto_sync);
  EXPECT_TRUE(config::normalize_xbox_policy(value, true).auto_sync);
}
