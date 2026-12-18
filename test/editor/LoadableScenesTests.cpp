#include "project/LoadableScenes.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

// Which scenes Play cooks, in the order it cooks them: a scene after every scene
// whose cooked form it names, directly or through data assets, since its own
// cook may read that one.
namespace
{
class LoadableScenesTest : public ::testing::Test
{
protected:
    LoadableScenesTest()
    {
        std::random_device seed;
        Root = std::filesystem::temp_directory_path() / ("sencha_loadable_scenes_" + std::to_string(seed()));
    }
    ~LoadableScenesTest() override
    {
        std::error_code ignored;
        std::filesystem::remove_all(Root, ignored);
    }

    void Write(const std::string& relative, const std::string& text) const
    {
        std::filesystem::create_directories((Root / relative).parent_path());
        std::ofstream(Root / relative, std::ios::trunc) << text;
    }

    // A scene whose one entity names `reference`, or nothing.
    void WriteScene(const std::string& relative, const std::string& reference = {}) const
    {
        const std::string components =
            reference.empty() ? "{}" : "{ Launcher: { shot: { asset: '" + reference + "' } } }";
        Write(relative, "{ format_version: 3, entities: [ { id: '00000000000000e1', components: " + components + " } ] }");
    }

    void WriteData(const std::string& relative, const std::string& reference) const
    {
        Write(relative, R"({ "type": "test.ability", "version": 1, "data": { "shot": { "asset": ")" + reference
                            + R"(" } } })");
    }

    std::vector<std::string> Refreshed()
    {
        const std::filesystem::path roots[] = { Root };
        (void)Scenes.Refresh(Root, roots);
        return { Scenes.Paths().begin(), Scenes.Paths().end() };
    }

    std::filesystem::path Root;
    LoadableScenes Scenes;
};
} // namespace

TEST_F(LoadableScenesTest, AScenePrecedesTheSceneThatNamesItsCookThroughADataAsset)
{
    WriteScene("prefabs/a_lamp.sscene");
    WriteScene("prefabs/enemy_x.sscene", "asset://abilities/y.sdata");
    WriteData("abilities/y.sdata", "asset://prefabs/projectiles/y.smap");
    WriteScene("prefabs/projectiles/y.sscene");

    EXPECT_EQ(Refreshed(), (std::vector<std::string>{ "asset://prefabs/a_lamp.sscene",
                                                      "asset://prefabs/projectiles/y.sscene",
                                                      "asset://prefabs/enemy_x.sscene" }));
}

TEST_F(LoadableScenesTest, ScenesThatNameEachOtherStillAppearOnceAfterTheRest)
{
    WriteScene("prefabs/a.sscene", "asset://abilities/to_b.sdata");
    WriteData("abilities/to_b.sdata", "asset://prefabs/b.smap");
    WriteScene("prefabs/b.sscene", "asset://prefabs/a.smap");
    WriteScene("prefabs/c.sscene");

    EXPECT_EQ(Refreshed(), (std::vector<std::string>{ "asset://prefabs/c.sscene", "asset://prefabs/a.sscene",
                                                      "asset://prefabs/b.sscene" }));
}

TEST_F(LoadableScenesTest, AnUnchangedProjectRefreshesToNothingNew)
{
    WriteScene("prefabs/lamp.sscene");
    const std::filesystem::path roots[] = { Root };
    EXPECT_TRUE(Scenes.Refresh(Root, roots));
    EXPECT_FALSE(Scenes.Refresh(Root, roots));

    WriteScene("levels/range.sscene", "asset://prefabs/lamp.sscene");
    EXPECT_TRUE(Scenes.Refresh(Root, roots));
    EXPECT_TRUE(Scenes.IsNamed("asset://prefabs/lamp.sscene"));
    EXPECT_FALSE(Scenes.IsNamed("asset://levels/range.sscene"));
}
