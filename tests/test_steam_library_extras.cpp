#include "src/steam_collections.h"
#include "src/steam_install.h"
#include "src/steam_integration.h"
#include "src/steam_sync_policy.h"

#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>

namespace fs = std::filesystem;
using namespace platf::steam;

namespace {
  // A throwaway Steam folder.
  struct steam_root_t {
    fs::path path = fs::temp_directory_path() / ("steam-extras-" + std::to_string(::getpid()) + "-" + ::testing::UnitTest::GetInstance()->current_test_info()->name());

    steam_root_t() {
      fs::remove_all(path);
      fs::create_directories(path / "steamapps");
    }

    ~steam_root_t() {
      std::error_code ec;
      fs::remove_all(path, ec);
    }

    void write(const fs::path &relative, const std::string &contents) const {
      fs::create_directories((path / relative).parent_path());
      std::ofstream(path / relative, std::ios::binary) << contents;
    }
  };

  constexpr char cloud[] = R"([
    ["user-collections.favorite", {"key":"user-collections.favorite","value":"{\"id\":\"favorite\",\"added\":[10,20],\"removed\":[]}"}],
    ["user-collections.hidden", {"value":"{\"id\":\"hidden\",\"added\":[30]}"}],
    ["user-collections.uc-1", {"value":"{\"id\":\"uc-1\",\"name\":\"Racing\",\"added\":[20,3000000000000]}"}],
    ["user-collections.uc-2", {"is_deleted":true,"value":"{\"id\":\"uc-2\",\"name\":\"Gone\",\"added\":[20]}"}],
    ["user-collections.uc-3", {"value":"not json"}],
    ["something-else", {"value":"{}"}]
  ])";
}  // namespace

TEST(SteamCollections, ReadsCloudCollectionsAndSkipsUnusableRows) {
  const auto found = parse_cloud_collections(cloud);
  ASSERT_EQ(found.size(), 2U);
  const auto by_app = collections_by_app(found);
  EXPECT_EQ(by_app.at(10), (std::vector<std::string> {"Favorites"}));
  EXPECT_EQ(by_app.at(20), (std::vector<std::string> {"Favorites", "Racing"}));
  EXPECT_FALSE(by_app.contains(30));
  EXPECT_TRUE(parse_cloud_collections("").empty());
  EXPECT_TRUE(parse_cloud_collections("{\"a\":1}").empty());
}

TEST(SteamCollections, UsesOnlyTheAccountThatSignedInLast) {
  steam_root_t root;
  root.write("config/loginusers.vdf", R"("users" { "76561197960265729" { "MostRecent" "0" } "76561197960265730" { "MostRecent" "1" } })");
  root.write("userdata/1/config/cloudstorage/cloud-storage-namespace-1.json", R"([["user-collections.a",{"value":"{\"id\":\"a\",\"name\":\"Someone else\",\"added\":[1]}"}]])");
  root.write("userdata/2/config/cloudstorage/cloud-storage-namespace-1.json", R"([["user-collections.b",{"value":"{\"id\":\"b\",\"name\":\"Mine\",\"added\":[1]}"}]])");
  const auto found = read_collections(root.path);
  ASSERT_EQ(found.size(), 1U);
  EXPECT_EQ(found[0].name, "Mine");
}

TEST(SteamCollections, SyncMirrorsAndClearsNames) {
  game_t game;
  game.app_id = 20;
  game.name = "Racer";
  game.installed = true;
  game.collections = {"Racing"};
  nlohmann::json root = {{"apps", nlohmann::json::array()}};
  ASSERT_TRUE(sync::policy::reconcile(root, {game}));
  auto &app = root["apps"][0];
  EXPECT_EQ(app["steam-collections"], nlohmann::json::array({"Racing"}));

  // The user's own collections are never touched by a sync.
  app["collections"] = {"Couch"};
  EXPECT_FALSE(sync::policy::reconcile(root, {game}));
  std::vector<game_t> games {game};
  sync::policy::apply_collection_policy(games, false);
  EXPECT_TRUE(sync::policy::reconcile(root, games));
  EXPECT_FALSE(root["apps"][0].contains("steam-collections"));
  EXPECT_EQ(root["apps"][0]["collections"], nlohmann::json::array({"Couch"}));
}

TEST(SteamInstall, ReportsStateAndProgressFromManifests) {
  const auto parse = [](const std::string &flags, const std::string &total, const std::string &done) {
    return parse_install_progress("\"AppState\" { \"appid\" \"42\" \"name\" \"Game\" \"StateFlags\" \"" + flags + "\" \"BytesToDownload\" \"" + total + "\" \"BytesDownloaded\" \"" + done + "\" }");
  };
  EXPECT_EQ(parse("4", "0", "0")->state, install_state_e::installed);
  EXPECT_EQ(parse("4", "0", "0")->percent(), 100);
  EXPECT_EQ(parse("1026", "200", "50")->state, install_state_e::downloading);
  EXPECT_EQ(parse("1026", "200", "50")->percent(), 25);
  EXPECT_EQ(parse("1538", "200", "50")->state, install_state_e::paused);
  EXPECT_EQ(parse("1026", "200", "200")->state, install_state_e::installing);
  EXPECT_EQ(parse("1026", "200", "200")->percent(), 99);
  EXPECT_EQ(parse("2", "0", "0")->state, install_state_e::queued);
  EXPECT_FALSE(parse("2", "0", "0")->percent());
  EXPECT_FALSE(parse("2048", "0", "0"));
  EXPECT_FALSE(parse_install_progress("garbage"));
}

TEST(SteamInstall, ListsDownloadsThatHaveNoGameFolderYet) {
  steam_root_t root;
  root.write("steamapps/appmanifest_42.acf", R"("AppState" { "appid" "42" "name" "Game" "StateFlags" "1026" "BytesToDownload" "10" "BytesDownloaded" "1" })");
  root.write("steamapps/notes.acf", R"("AppState" { "appid" "43" "StateFlags" "4" })");
  const auto found = install_progress({root.path});
  ASSERT_EQ(found.size(), 1U);
  EXPECT_EQ(found[0].app_id, 42U);
  EXPECT_EQ(found[0].percent(), 10);
}

TEST(SteamInstall, BuildsOnlyNumericUris) {
  EXPECT_EQ(install_uri(42), "steam://install/42");
  EXPECT_EQ(install_uri(0), "");
}
