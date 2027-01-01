#include <core/config/AppConfig.h>
#include <core/json/JsonParser.h>

#include <gtest/gtest.h>

#include <optional>
#include <string>

TEST(AppConfig, AnApplicationsFolderIsItsIdOrComesFromItsName)
{
    struct Case
    {
        EngineAppConfig App;
        std::string Folder;
    };
    const Case cases[] = {
        { { .Id = "tea", .Name = "Tea House" }, "tea" },
        { { .Name = "Sencha FPS Template" }, "sencha-fps-template" },
        { { .Name = "  Weird -- Name!! " }, "weird-name" },
        { { .Name = "MY GAME" }, "my-game" },
        { { .Name = "---" }, "sencha-application" },
        { {}, "sencha-application" },
    };
    for (const Case& each : cases)
        EXPECT_EQ(ApplicationFolderName(each.App), each.Folder) << each.App.Name;
}

TEST(AppConfig, ADescriptionLeavesOutWhatIsNotStated)
{
    EXPECT_EQ(DescribeApplication({ .Name = "Tea" }), "Tea");
    EXPECT_EQ(DescribeApplication({ .Name = "Tea", .Version = "1.2" }), "Tea 1.2");
    EXPECT_EQ(DescribeApplication({ .Name = "Tea", .Version = "1.2", .Build = "9f3c" }), "Tea 1.2 (build 9f3c)");
}

TEST(AppConfig, ReadsAnIdentity)
{
    const std::optional<EngineAppConfig> app = DeserializeAppConfig(
        *JsonParse(R"({ "id": "tea-house", "name": "Tea House", "version": "1.2", "build": "9f3c" })"));
    ASSERT_TRUE(app.has_value());
    EXPECT_EQ(app->Id, "tea-house");
    EXPECT_EQ(app->Name, "Tea House");
    EXPECT_EQ(app->Version, "1.2");
    EXPECT_EQ(app->Build, "9f3c");
}

TEST(AppConfig, AnIdThatIsNoFolderNameIsRefused)
{
    for (const char* id : { "../evil", "Tea", "tea house", "tea--house", "-tea", "tea/house" })
    {
        AppConfigError error;
        EXPECT_FALSE(DeserializeAppConfig(JsonValue(JsonValue::Object{ { "id", JsonValue(id) } }), &error).has_value())
            << id;
        EXPECT_NE(error.Message.find("'id'"), std::string::npos) << error.Message;
    }
}
