#include "src/config_xbox.h"
#include "src/xbox_library.h"
#include "src/xbox_sync_policy.h"

#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>

namespace fs = std::filesystem;
using namespace platf::xbox;

namespace {
  constexpr char manifest[] = R"(<?xml version="1.0" encoding="utf-8"?>
<Game configVersion="1">
  <Identity Name="Contoso.Racer" Publisher="CN=Microsoft Corporation, O=Microsoft Corporation, L=Redmond, S=Washington, C=US" Version="1.0.0.0"/>
  <ExecutableList>
    <Executable Name="console.exe" Id="Console" TargetDeviceFamily="Scarlett"/>
    <Executable Name="racer.exe" Id="Game" TargetDeviceFamily="PC"/>
  </ExecutableList>
  <ShellVisuals DefaultDisplayName="Contoso Racer" Square480x480Logo="art\logo.png" StoreLogo="..\outside.png"/>
  <StoreId>9NABCDEFGH12</StoreId>
</Game>)";

  std::string gaming_root(const std::vector<std::u16string> &paths) {
    std::string result = "RGBX";
    result += static_cast<char>(paths.size());
    result += std::string(3, '\0');
    for (const auto &path : paths) {
      for (const auto unit : path + u'\0') {
        result += static_cast<char>(unit & 0xff);
        result += static_cast<char>(unit >> 8);
      }
    }
    return result;
  }

  game_t racer() {
    game_t game;
    game.package_family = "Contoso.Racer_8wekyb3d8bbwe";
    game.application_id = "Game";
    game.name = "Contoso Racer";
    game.install_dir = "/games/Contoso Racer/Content";
    game.installed = true;
    return game;
  }
}  // namespace

TEST(XboxLibrary, DerivesWindowsPackageFamilyName) {
  // The publisher ID every Microsoft package on Windows carries.
  EXPECT_EQ(package_family_name("Contoso.Racer", "CN=Microsoft Corporation, O=Microsoft Corporation, L=Redmond, S=Washington, C=US"), "Contoso.Racer_8wekyb3d8bbwe");
  EXPECT_EQ(package_family_name("bad name&calc", "CN=x"), "");
  EXPECT_EQ(package_family_name("Contoso", ""), "");
}

TEST(XboxLibrary, ReadsGamingRootAndRejectsPathsOutsideTheDrive) {
  const auto found = parse_gaming_root(gaming_root({u"XboxGames", u"\\Games\\Xbox", u"..\\Windows"}));
  ASSERT_EQ(found.size(), 2U);
  EXPECT_EQ(found[0], fs::path("XboxGames"));
  EXPECT_EQ(found[1], fs::path("Games/Xbox"));
  EXPECT_TRUE(parse_gaming_root("RGB").empty());
  EXPECT_TRUE(parse_gaming_root(std::string("RGBX\xff\xff\xff\xff" "a", 9)).empty());
}

TEST(XboxLibrary, ScansInstalledGames) {
  const auto root = fs::temp_directory_path() / ("xbox-library-" + std::to_string(::getpid()));
  fs::remove_all(root);
  const auto content = root / "Contoso Racer" / "Content";
  fs::create_directories(content / "art");
  std::ofstream(content / "MicrosoftGame.config") << manifest;
  std::ofstream(content / "art/logo.png") << "png";
  std::ofstream(root / "Contoso Racer/outside.png") << "png";
  fs::create_directories(root / "Not a game");
  const auto found = scan_libraries({root, root / "missing"});
  fs::remove_all(root);
  ASSERT_EQ(found.size(), 1U);
  EXPECT_EQ(found[0].name, "Contoso Racer");
  EXPECT_EQ(found[0].application_id, "Game");
  EXPECT_EQ(found[0].store_id, "9NABCDEFGH12");
  EXPECT_EQ(found[0].image_path, content / "art/logo.png");
  EXPECT_EQ(launch_command(found[0]), "explorer.exe shell:AppsFolder\\Contoso.Racer_8wekyb3d8bbwe!Game");
}

TEST(XboxLibrary, FallsBackToTheFolderNameForLocalizedTitles) {
  std::string xml = manifest;
  xml.replace(xml.find("DefaultDisplayName=\"Contoso Racer\""), 34, "DefaultDisplayName=\"ms-resource:Name\"");
  EXPECT_EQ(parse_game_config(xml, "/games/My Racer/Content")->name, "My Racer");
  EXPECT_FALSE(parse_game_config("<Game/>", "/games"));
  EXPECT_FALSE(parse_game_config("nope", "/games"));
}

TEST(XboxLibrary, NeverPutsUnexpectedTextInACommand) {
  auto game = racer();
  game.application_id = "Game & calc";
  EXPECT_EQ(launch_command(game), "");
  EXPECT_EQ(install_uri("9NABCDEFGH12"), "msxbox://game/?productId=9NABCDEFGH12");
  EXPECT_EQ(install_uri("9NABCDEFGH1\""), "");
  EXPECT_EQ(install_uri("9nabcdefgh12"), "");
}

TEST(XboxLibrary, ParsesCatalogue) {
  EXPECT_EQ(parse_catalog_ids(R"([{"siglId":"x","title":"PC"},{"id":"9NABCDEFGH12"},{"id":"9NABCDEFGH12"},{"id":"bad"},7])"), (std::vector<std::string> {"9NABCDEFGH12"}));
  EXPECT_TRUE(parse_catalog_ids("<html>").empty());
  const auto games = parse_catalog_products(R"({"Products":[
    {"ProductId":"9NABCDEFGH12","Properties":{"PackageFamilyName":"Contoso.Racer_8wekyb3d8bbwe"},
     "LocalizedProperties":[{"ProductTitle":"Racer","Images":[{"ImagePurpose":"BoxArt","Uri":"//img/box"},{"ImagePurpose":"Poster","Uri":"//img/poster"},{"ImagePurpose":"Poster","Uri":"javascript:x"}]}]},
    {"ProductId":"9NABCDEFGH13","LocalizedProperties":[]}, 5]})");
  ASSERT_EQ(games.size(), 1U);
  EXPECT_EQ(games[0].name, "Racer");
  EXPECT_FALSE(games[0].installed);
  EXPECT_EQ(games[0].image_url, "https://img/poster?w=300&h=450");
}

TEST(XboxSync, AddsUpdatesAndRemovesOnlyItsOwnEntries) {
  using sync::policy::reconcile;
  nlohmann::json root = {{"apps", {{{"name", "Manual"}}}}};
  ASSERT_TRUE(reconcile(root, {racer()}));
  ASSERT_EQ(root["apps"].size(), 2U);
  auto &app = root["apps"][1];
  EXPECT_EQ(app["xbox-id"], "Contoso.Racer_8wekyb3d8bbwe");
  EXPECT_EQ(app["uuid"], sync::policy::canonical_app_uuid("contoso.racer_8WEKYB3D8BBWE"));
  EXPECT_EQ(app["uuid"].get<std::string>().size(), 36U);

  // The user's collections, cover and per-game settings survive a sync.
  app["collections"] = {"Racing"};
  app["image-path"] = "mine.png";
  app["config-overrides"] = {{"hevc_mode", "3"}};
  const auto edited = app;
  EXPECT_FALSE(reconcile(root, {racer()}));
  EXPECT_EQ(root["apps"][1], edited);

  EXPECT_FALSE(reconcile(root, {}, false));
  EXPECT_TRUE(reconcile(root, {}));
  EXPECT_EQ(root["apps"], nlohmann::json({{{"name", "Manual"}}}));
}

TEST(XboxSync, RespectsExclusionsAndManualEntries) {
  using sync::policy::reconcile;
  nlohmann::json root = nlohmann::json::object();
  EXPECT_FALSE(reconcile(root, {racer()}, true, {{"", "contoso racer"}}));
  root["apps"] = {{{"name", "My racer"}, {"xbox-id", "Contoso.Racer_8wekyb3d8bbwe"}}};
  EXPECT_FALSE(reconcile(root, {racer()}));
}

TEST(XboxConfig, ParsesAndConsumesItsKeys) {
  std::unordered_map<std::string, std::string> vars {{"xbox_enabled", "enabled"}, {"xbox_catalog", "off"}, {"xbox_exclude_games", R"([{"id":"a","name":"A"},"b"])"}, {"other", "1"}};
  const auto parsed = config::parse_xbox(vars);
  EXPECT_TRUE(parsed.enabled);
  EXPECT_TRUE(parsed.auto_sync);
  EXPECT_FALSE(parsed.catalog);
  EXPECT_EQ(parsed.exclude_games_meta.size(), 2U);
  EXPECT_EQ(vars.size(), 1U);
}
