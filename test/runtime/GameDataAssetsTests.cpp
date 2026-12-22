// The host takes back out exactly what a game's data hook registered, and
// keeps whatever it cannot take, with its schema, for a later call.

#include <app/Game.h>
#include <app/GameDataAssets.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/logging/Logger.h>
#include <core/logging/LoggingProvider.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <gtest/gtest.h>

#include <set>
#include <string>

namespace
{
DataAssetTypeRegistration Type(std::string name)
{
    return DataAssetTypeRegistration{ .Name = std::move(name),
                                      .CurrentVersion = 1,
                                      .Compile = [](const JsonValue&) { return DataAssetCompileResult{}; } };
}

DataSchema Schema(std::string name)
{
    DataSchema schema;
    schema.TypeName = std::move(name);
    schema.Root.Kind = DataFieldKind::Record;
    return schema;
}

struct TwoTypeGame final : Game
{
    void OnRegisterDataAssetTypes(DataAssetTypeRegistry& types, DataSchemaRegistry& schemas) override
    {
        for (const char* name : { "test.kept", "test.held" })
        {
            (void)types.Register(Type(name));
            (void)schemas.Register(Schema(name));
        }
    }
};

struct GameDataAssetsTest : testing::Test
{
    LoggingProvider Logging;
    ComponentSerializerRegistry Serializers;
    RuntimeAssets Assets{ Logging, Serializers };
    TwoTypeGame Module;
    Logger Log{ Logging, "test" };
};
} // namespace

TEST_F(GameDataAssetsTest, TakesOutWhatTheHookAddedAndNothingElse)
{
    const std::size_t engineTypes = Assets.DataTypes.Entries().size();
    RegisterGameDataAssets(Module, Assets);
    EXPECT_EQ(Assets.DataTypes.Entries().size(), engineTypes + 2);

    EXPECT_TRUE(UnregisterGameDataAssets(Assets, Log).empty());
    EXPECT_EQ(Assets.DataTypes.Entries().size(), engineTypes);
    EXPECT_EQ(Assets.DataTypes.Find("test.kept"), nullptr);
    EXPECT_EQ(Assets.DataSchemas.Find("test.held"), nullptr);
    EXPECT_TRUE(Assets.GameDataTypes.empty());
    EXPECT_TRUE(Assets.GameDataSchemas.empty());
}

TEST_F(GameDataAssetsTest, ATypeStillInUseStaysWithItsSchemaUntilItIsFree)
{
    std::set<std::string> resident{ "test.held" };
    Assets.DataTypes.SetResidentQuery([&](std::string_view name) { return resident.contains(std::string(name)); });
    RegisterGameDataAssets(Module, Assets);

    EXPECT_EQ(UnregisterGameDataAssets(Assets, Log), std::vector<std::string>{ "test.held" });
    EXPECT_EQ(Assets.DataTypes.Find("test.kept"), nullptr);
    EXPECT_EQ(Assets.DataSchemas.Find("test.kept"), nullptr);
    EXPECT_NE(Assets.DataTypes.Find("test.held"), nullptr);
    EXPECT_NE(Assets.DataSchemas.Find("test.held"), nullptr);

    resident.clear();
    EXPECT_TRUE(UnregisterGameDataAssets(Assets, Log).empty());
    EXPECT_EQ(Assets.DataTypes.Find("test.held"), nullptr);
    EXPECT_EQ(Assets.DataSchemas.Find("test.held"), nullptr);
}
