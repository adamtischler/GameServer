#include "src/home.h"
#include "src/home_auth.h"
#include "src/home_catalog.h"

#include <gtest/gtest.h>

using namespace std::literals;

TEST(HomeSettings, DefaultsToHomeOnlyAndAcceptsTheOtherModes) {
  const auto mode = [](const char *value) {
    std::unordered_map<std::string, std::string> vars {{"home_mode", value}};
    const auto result = home::parse_settings(vars).mode;
    EXPECT_TRUE(vars.empty());
    return result;
  };
  std::unordered_map<std::string, std::string> none;
  EXPECT_EQ(home::parse_settings(none).mode, home::mode_e::only);
  EXPECT_EQ(mode("First"), home::mode_e::first);
  EXPECT_EQ(mode("off"), home::mode_e::off);
  EXPECT_EQ(mode("nonsense"), home::mode_e::only);
}

TEST(HomeSettings, NeverHidesGamesBehindAStartScreenThatCannotOpen) {
  using home::listed;
  using home::mode_e;
  EXPECT_TRUE(listed(mode_e::only, true, home::app_uuid));
  EXPECT_FALSE(listed(mode_e::only, true, "game"));
  EXPECT_TRUE(listed(mode_e::first, true, "game"));
  EXPECT_TRUE(listed(mode_e::first, true, home::app_uuid));
  EXPECT_TRUE(listed(mode_e::only, false, "game"));
  EXPECT_FALSE(listed(mode_e::only, false, home::app_uuid));
  EXPECT_FALSE(listed(mode_e::off, true, home::app_uuid));
}

TEST(HomeCredentials, CodeWorksOnceAndExpires) {
  home::credentials_t credentials;
  const auto now = home::credentials_t::clock::now();
  EXPECT_FALSE(credentials.redeem("", now));
  EXPECT_FALSE(credentials.authorized(""));
  const auto code = credentials.issue_code(now);
  EXPECT_FALSE(credentials.redeem("wrong", now));
  const auto token = credentials.redeem(code, now + 1min);
  ASSERT_TRUE(token);
  EXPECT_NE(*token, code);
  EXPECT_FALSE(credentials.redeem(code, now + 1min));
  EXPECT_TRUE(credentials.authorized(*token));
  EXPECT_FALSE(credentials.authorized(code));

  const auto late = credentials.issue_code(now);
  EXPECT_FALSE(credentials.redeem(late, now + 2min));
  EXPECT_TRUE(credentials.authorized(*token)) << "issuing a new code must not sign out the open page";
  credentials.revoke();
  EXPECT_FALSE(credentials.authorized(*token));
}

TEST(HomeCatalog, MergesOwnAndMirroredCollections) {
  const nlohmann::json root = {{"apps", {
    {{"uuid", "a"}, {"steam-id", "1"}, {"collections", {"Couch", "racing"}}, {"steam-collections", {"Racing", " Indie "}}},
    {{"uuid", "b"}, {"xbox-id", "x"}, {"collections", {"Racing"}}},
    {{"uuid", "c"}, {"collections", "not a list"}},
    {{"name", "no uuid"}},
    7,
  }}};
  const auto entries = home::catalog::read(root);
  ASSERT_EQ(entries.size(), 3U);
  EXPECT_EQ(entries.at("a").source, "steam");
  EXPECT_EQ(entries.at("a").collections, (std::vector<std::string> {"Couch", "racing", "Indie"}));
  EXPECT_EQ(entries.at("b").source, "xbox");
  EXPECT_EQ(entries.at("c").source, "custom");
  // Steam and Xbox games meet in one collection, whatever the capitals.
  const auto groups = home::catalog::group(entries, {"a", "b"});
  ASSERT_EQ(groups.size(), 3U);
  EXPECT_EQ(groups.at("racing"), (std::vector<std::string> {"a", "b"}));
  EXPECT_EQ(home::catalog::group(entries, {"b"}).size(), 1U);
}

TEST(HomeCatalog, AssignsOnlyUsableNames) {
  nlohmann::json app = {{"uuid", "a"}, {"steam-collections", {"Racing"}}, {"cmd", "x"}};
  EXPECT_TRUE(home::catalog::assign(app, {" Couch ", "couch", "RACING"}));
  EXPECT_EQ(app["collections"], nlohmann::json::array({"Couch"}));
  EXPECT_FALSE(home::catalog::assign(app, {""}));
  EXPECT_FALSE(home::catalog::assign(app, "Couch"));
  EXPECT_FALSE(home::catalog::assign(app, {std::string(101, 'x')}));
  EXPECT_FALSE(home::catalog::assign(app, {5}));
  EXPECT_EQ(app["collections"], nlohmann::json::array({"Couch"}));
  EXPECT_TRUE(home::catalog::assign(app, nlohmann::json::array()));
  EXPECT_FALSE(app.contains("collections"));
  EXPECT_EQ(app["cmd"], "x");
}

TEST(HomeCatalog, HidesSessionControls) {
  EXPECT_TRUE(home::catalog::hidden(home::app_uuid));
  EXPECT_TRUE(home::catalog::hidden("E16CBE1B-295D-4632-9A76-EC4180C857D3"));
  EXPECT_FALSE(home::catalog::hidden("a"));
  EXPECT_TRUE(home::catalog::matches("Forza Horizon", "horiz"));
  EXPECT_FALSE(home::catalog::matches("Forza", "halo"));
}
