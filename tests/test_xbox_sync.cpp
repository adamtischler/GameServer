#include "src/xbox_sync_policy.h"

#include <gtest/gtest.h>

namespace {
  platf::xbox::game_t game(std::string family, std::string app_id, std::string name) {
    platf::xbox::game_t result;
    result.package_family = std::move(family);
    result.app_id = std::move(app_id);
    result.aumid = result.package_family + "!" + result.app_id;
    result.package_full_name = result.package_family + "_1.0.0.0_x64__";
    result.name = std::move(name);
    result.install_dir = "C:/XboxGames/Example/Content";
    return result;
  }

  nlohmann::json empty_root() {
    return {{"apps", nlohmann::json::array()}};
  }

  const auto witcher = game("CDPROJEKTSA.Witcher3GOTY_0xkrdv0gjmk28", "witcher3", "The Witcher 3");
  const auto minecraft = game("Microsoft.MinecraftUWP_8wekyb3d8bbwe", "Game", "Minecraft for Windows");
}  // namespace

TEST(XboxSync, AddsInstalledGamesWithLaunchCommandAndStableUuid) {
  auto root = empty_root();
  ASSERT_TRUE(platf::xbox::sync::policy::reconcile(root, {witcher, minecraft}));
  ASSERT_EQ(root["apps"].size(), 2U);
  const auto &app = root["apps"][0];
  EXPECT_EQ(app["name"], "The Witcher 3");
  EXPECT_EQ(app["xbox-managed"], "auto");
  EXPECT_EQ(app["xbox-aumid"], witcher.aumid);
  EXPECT_EQ(app["cmd"], "cmd /c start \"\" \"shell:AppsFolder\\" + witcher.aumid + "\"");
  EXPECT_TRUE(app["auto-detach"].get<bool>());
  EXPECT_EQ(app["image-path"], "./assets/box.png");
  EXPECT_EQ(app["uuid"], platf::xbox::sync::policy::canonical_app_uuid(witcher.aumid));
  EXPECT_EQ(app["uuid"].get<std::string>().size(), 36U);

  // A second pass with the same games changes nothing.
  EXPECT_FALSE(platf::xbox::sync::policy::reconcile(root, {witcher, minecraft}));
}

TEST(XboxSync, UuidIsCaseInsensitiveAndDiffersPerGame) {
  using platf::xbox::sync::policy::canonical_app_uuid;
  EXPECT_EQ(canonical_app_uuid("A.B_x!Game"), canonical_app_uuid("a.b_X!game"));
  EXPECT_NE(canonical_app_uuid(witcher.aumid), canonical_app_uuid(minecraft.aumid));
  EXPECT_EQ(canonical_app_uuid(witcher.aumid).rfind("58424f58-", 0), 0U);
}

TEST(XboxSync, RemovesUninstalledGamesOnlyWhenAllowed) {
  auto root = empty_root();
  platf::xbox::sync::policy::reconcile(root, {witcher, minecraft});
  EXPECT_FALSE(platf::xbox::sync::policy::reconcile(root, {witcher}, false));
  EXPECT_EQ(root["apps"].size(), 2U);
  EXPECT_TRUE(platf::xbox::sync::policy::reconcile(root, {witcher}, true));
  ASSERT_EQ(root["apps"].size(), 1U);
  EXPECT_EQ(root["apps"][0]["xbox-aumid"], witcher.aumid);
}

TEST(XboxSync, ExclusionsRemoveManagedEntriesByAumidFamilyOrName) {
  for (const auto &exclusion : std::vector<config::id_name_t> {
         {witcher.aumid, {}},
         {witcher.package_family, {}},
         {{}, "the witcher 3"},
       }) {
    auto root = empty_root();
    platf::xbox::sync::policy::reconcile(root, {witcher, minecraft});
    EXPECT_TRUE(platf::xbox::sync::policy::reconcile(root, {witcher, minecraft}, true, {exclusion}));
    ASSERT_EQ(root["apps"].size(), 1U);
    EXPECT_EQ(root["apps"][0]["xbox-aumid"], minecraft.aumid);
  }
}

TEST(XboxSync, KeepsUserHooksAndArtOnManagedEntries) {
  auto root = empty_root();
  platf::xbox::sync::policy::reconcile(root, {witcher});
  auto &app = root["apps"][0];
  app["prep-cmd"] = nlohmann::json::array({{{"do", "fix-resolution.cmd"}, {"undo", "restore.cmd"}}});
  app["image-path"] = "C:/covers/custom.png";

  auto renamed = witcher;
  renamed.name = "The Witcher 3: Wild Hunt";
  renamed.logo_path = "C:/Vibepollo/config/covers/xbox/witcher.png";
  EXPECT_TRUE(platf::xbox::sync::policy::reconcile(root, {renamed}));
  const auto &updated = root["apps"][0];
  EXPECT_EQ(updated["name"], "The Witcher 3: Wild Hunt");
  EXPECT_EQ(updated["prep-cmd"][0]["do"], "fix-resolution.cmd");
  EXPECT_EQ(updated["image-path"], "C:/covers/custom.png");
}

TEST(XboxSync, NeverTouchesHandMadeEntriesOrMonitorProfiles) {
  nlohmann::json root = {{"apps", nlohmann::json::array({
    {{"name", "My Witcher shortcut"}, {"xbox-aumid", witcher.aumid}, {"cmd", "custom"}},
    {{"name", "Desk monitor"}, {"xbox-aumid", minecraft.aumid}, {"xbox-managed", "auto"},
     {"remote-monitor-profile", true}},
    {{"name", "Desktop"}},
  })}};
  // The hand-made Witcher entry blocks a duplicate; nothing else is added or removed.
  EXPECT_FALSE(platf::xbox::sync::policy::reconcile(root, {witcher}, true));
  ASSERT_EQ(root["apps"].size(), 3U);
  EXPECT_EQ(root["apps"][0]["cmd"], "custom");
}

TEST(XboxSync, UsesCopiedTileInPlaceOfPlaceholder) {
  auto root = empty_root();
  platf::xbox::sync::policy::reconcile(root, {witcher});
  auto with_tile = witcher;
  with_tile.logo_path = "C:/Vibepollo/config/covers/xbox/witcher.png";
  EXPECT_TRUE(platf::xbox::sync::policy::reconcile(root, {with_tile}));
  EXPECT_EQ(root["apps"][0]["image-path"], "C:/Vibepollo/config/covers/xbox/witcher.png");
}

TEST(XboxSync, DropsDuplicateManagedEntries) {
  auto root = empty_root();
  platf::xbox::sync::policy::reconcile(root, {witcher});
  root["apps"].push_back(root["apps"][0]);
  EXPECT_TRUE(platf::xbox::sync::policy::reconcile(root, {witcher}));
  EXPECT_EQ(root["apps"].size(), 1U);
}

TEST(XboxSync, FingerprintFollowsInstalledGames) {
  using platf::xbox::sync::policy::source_fingerprint;
  EXPECT_EQ(source_fingerprint({witcher}), source_fingerprint({witcher}));
  EXPECT_NE(source_fingerprint({witcher}), source_fingerprint({witcher, minecraft}));
  auto updated = witcher;
  updated.package_full_name = "CDPROJEKTSA.Witcher3GOTY_2.0.0.0_x64__0xkrdv0gjmk28";
  EXPECT_NE(source_fingerprint({witcher}), source_fingerprint({updated}));
}
