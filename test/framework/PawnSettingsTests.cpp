#include <gtest/gtest.h>

#include <assets/data/DataAssetTypeRegistry.h>
#include <assets/data/DataType.h>
#include <core/json/JsonParser.h>
#include <core/json/JsonValue.h>
#include <core/metadata/DataSchema.h>
#include <pawn/PawnSettings.h>

#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>

namespace
{
    struct SettingsTypes
    {
        SettingsTypes() { EXPECT_TRUE(RegisterDataType<PawnSettings>(Types, Schemas)); }

        [[nodiscard]] DataAssetCompileResult Compile(const JsonValue& data) const
        {
            return Types.Find(kPawnSettingsType)->Compile(data);
        }

        DataAssetTypeRegistry Types;
        DataSchemaRegistry Schemas;
    };

    JsonValue ParseData(std::string_view json)
    {
        const std::optional<JsonValue> parsed = JsonParse(json);
        EXPECT_TRUE(parsed.has_value()) << "test document is not valid json";
        return parsed.has_value() ? *parsed : JsonValue{};
    }

    std::string ReadRepoFile(std::string_view relativePath)
    {
        std::ifstream file(std::filesystem::path(SENCHA_REPO_ROOT) / relativePath);
        if (!file)
            return {};
        std::ostringstream contents;
        contents << file.rdbuf();
        return contents.str();
    }
}

TEST(PawnSettings, CompilesTheSceneWithADependency)
{
    SettingsTypes settings;
    const DataAssetCompileResult result = settings.Compile(ParseData(R"({
        "player_pawn": "asset://prefabs/player_pawn.smap"
    })"));
    ASSERT_TRUE(result.Error.empty()) << result.Error;
    const auto* compiled = static_cast<const PawnSettings*>(result.Value.get());
    ASSERT_NE(compiled, nullptr);
    EXPECT_EQ(compiled->PlayerPawn, "asset://prefabs/player_pawn.smap");
    ASSERT_EQ(result.Dependencies.size(), 1u);
    EXPECT_EQ(result.Dependencies[0].Type, AssetType::Scene);
}

TEST(PawnSettings, AnAbsentPawnMeansNoBody)
{
    SettingsTypes settings;
    const DataAssetCompileResult result = settings.Compile(ParseData("{}"));
    ASSERT_TRUE(result.Error.empty()) << result.Error;
    const auto* compiled = static_cast<const PawnSettings*>(result.Value.get());
    ASSERT_NE(compiled, nullptr);
    EXPECT_TRUE(compiled->PlayerPawn.empty());
    EXPECT_TRUE(result.Dependencies.empty());
}

TEST(PawnSettings, ANonStringSceneIsRejected)
{
    SettingsTypes settings;
    const DataAssetCompileResult result = settings.Compile(ParseData(R"({ "player_pawn": 7 })"));
    EXPECT_FALSE(result.Error.empty());
    EXPECT_EQ(result.Value, nullptr);
}

// Every template ships one, and each names a prefab.
TEST(PawnSettings, EachTemplatesShippedSettingsCompile)
{
    for (const std::string_view game : { "arena", "fps", "horror", "platformer" })
    {
        const std::string text = ReadRepoFile("templates/" + std::string(game) + "/assets/data/pawn.sdata");
        ASSERT_FALSE(text.empty()) << game;
        const JsonValue envelope = ParseData(text);
        const JsonValue* type = envelope.Find("type");
        ASSERT_NE(type, nullptr) << game;
        EXPECT_EQ(type->AsString(), kPawnSettingsType) << game;
        const JsonValue* data = envelope.Find("data");
        ASSERT_NE(data, nullptr) << game;

        SettingsTypes settings;
        const DataAssetCompileResult result = settings.Compile(*data);
        EXPECT_TRUE(result.Error.empty()) << game << ": " << result.Error;
        const auto* compiled = static_cast<const PawnSettings*>(result.Value.get());
        ASSERT_NE(compiled, nullptr) << game;
        EXPECT_FALSE(compiled->PlayerPawn.empty()) << game;
    }
}
