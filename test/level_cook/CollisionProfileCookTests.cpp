// A collider names its collision profile in the scene, and a profile the project's
// content does not declare stops the cook by name.

#include "CookedSmapReaders.h"
#include "document/DocumentCook.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"

#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetRegistry.h>
#include <core/logging/ILogSink.h>
#include <core/logging/LoggingProvider.h>
#include <physics/CollisionProfiles.h>
#include <physics/components/Collider.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>

namespace
{
namespace fs = std::filesystem;

struct MessageSink final : ILogSink
{
    void Write(LogLevel, std::string_view, std::string_view message) override { Messages.emplace_back(message); }

    bool Said(std::string_view text) const
    {
        return std::ranges::any_of(Messages, [&](const std::string& line) { return line.find(text) != line.npos; });
    }

    std::vector<std::string> Messages;
};

class CollisionProfileCookTest : public ::testing::Test
{
protected:
    static void SetUpTestSuite() { RegisterDocumentSerializers(); }

    void SetUp() override
    {
        fs::remove_all(Root);
        fs::create_directories(Root / "levels");
        fs::create_directories(Root / "materials/dev");
        std::ofstream(Root / "materials/dev/gray.smat") << "{}";
    }
    void TearDown() override { fs::remove_all(Root); }

    void Declare()
    {
        std::ofstream(Root / "collision.sdata") << R"({ "type": "physics.collision_profiles", "version": 1, "data": {
            "profiles": [ { "name": "Player Clip", "is": [ "World" ], "meets": [ "Character" ] } ] } })";
    }

    DocumentCookResult Cook(RuntimeAssets& assets)
    {
        (void)ScanAssetsDirectory(Root.generic_string(), assets.Registry, assets.Assets.Kinds());
        return CookDocument(Root / "levels/room.sscene", Root, 16.0, &Logging, &assets);
    }

    fs::path Root = fs::temp_directory_path()
                  / ("sencha_profilecook_" + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
    LoggingProvider Logging;
    MessageSink& Log = Logging.AddSink<MessageSink>();
    ComponentSerializerRegistry Serializers;
};

constexpr std::string_view kRoom = R"({
  format_version: 3,
  entities: [
    { id: '00000000000000aa',
      components: {
        Transform: { local: { position: [1, 2, 3], rotation: [0, 0, 0, 1], scale: [1, 1, 1] } },
        collider: { shape: { type: 'box', half_extents: [1, 1, 1] }, profile: 'Player Clip' },
      } },
  ],
})";
} // namespace

TEST_F(CollisionProfileCookTest, ADeclaredProfileIsCookedByName)
{
    Declare();
    std::ofstream(Root / "levels/room.sscene") << kRoom;
    RuntimeAssets assets(Logging, Serializers, RuntimeAssets::ReferenceOnly{});
    const DocumentCookResult result = Cook(assets);
    ASSERT_TRUE(result.Success) << result.Error;
    const std::optional<JsonValue> collider =
        FindFirstCookedComponent(ReadCookedScene(result.CookedScenePath), "collider");
    ASSERT_TRUE(collider.has_value());
    ASSERT_NE(collider->Find("profile"), nullptr);
    EXPECT_EQ(collider->Find("profile")->AsString(), "Player Clip");
}

TEST_F(CollisionProfileCookTest, AnUndeclaredProfileStopsTheCookByName)
{
    std::ofstream(Root / "levels/room.sscene") << kRoom;
    RuntimeAssets assets(Logging, Serializers, RuntimeAssets::ReferenceOnly{});
    const DocumentCookResult result = Cook(assets);
    EXPECT_FALSE(result.Success);
    EXPECT_FALSE(fs::exists(Root / ".cooked/levels/room.smap"));
    EXPECT_TRUE(Log.Said("'profile' names collision profile 'Player Clip', which this content does not declare"));
}
