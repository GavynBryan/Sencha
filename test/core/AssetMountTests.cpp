#include "support/MemoryContent.h"

#include <core/assets/AssetRegistry.h>
#include <core/logging/LoggingProvider.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

// What a later mount does to an earlier one's assets: docs/assets/architecture.md, "Mounts".
namespace
{
    struct MountedRegistry
    {
        LoggingProvider Logging;
        AssetRegistry Registry{ Logging };
        ContentMountId Engine = Registry.AddMount("/content/engine").value();
        ContentMountId Game = Registry.AddMount("/content/game").value();
        ContentMountId Mod = Registry.AddMount("/content/mod").value();
    };

    AssetRecord Texture(ContentMountId mount, std::string path, std::string_view text, AssetId id = {})
    {
        return AssetRecord{
            .Type = AssetType::Texture,
            .SourceKind = AssetSourceKind::File,
            .Path = std::move(path),
            .Content = MemoryContent(text),
            .Id = id,
            .Mount = mount,
        };
    }

    std::string TextAt(const AssetRegistry& registry, std::string_view path)
    {
        const AssetRecord* record = registry.FindByPath(path);
        std::vector<std::byte> bytes;
        std::string why;
        if (record == nullptr || !ReadAssetBytes(*record, bytes, why))
            return "nothing";
        return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    }

    constexpr std::string_view kWall = "asset://wall.png";
}

TEST(AssetMounts, TheLatestMountIsReadWhateverOrderTheyRegisterIn)
{
    MountedRegistry m;
    ASSERT_TRUE(m.Registry.Register(Texture(m.Game, "asset://wall.png", "game")));
    ASSERT_TRUE(m.Registry.Register(Texture(m.Mod, "asset://wall.png", "mod")));
    ASSERT_TRUE(m.Registry.Register(Texture(m.Engine, "asset://wall.png", "engine")));

    EXPECT_EQ(TextAt(m.Registry, kWall), "mod");
    const std::vector<const AssetRecord*> holders = m.Registry.HoldersOf(kWall);
    ASSERT_EQ(holders.size(), 3u);
    EXPECT_EQ(holders[0]->Mount, m.Mod);
    EXPECT_EQ(holders[1]->Mount, m.Game);
    EXPECT_EQ(holders[2]->Mount, m.Engine);
}

// The same id as when the mounts register in order, whether or not a file states one.
TEST(AssetMounts, AnEarlierMountThatRegistersLateStillDecidesTheId)
{
    MountedRegistry m;
    ASSERT_TRUE(m.Registry.Register(Texture(m.Mod, "asset://wall.png", "mod", AssetId{ 0xcc })));
    ASSERT_TRUE(m.Registry.Register(Texture(m.Game, "asset://wall.png", "game", AssetId{ 0xbb })));
    EXPECT_EQ(m.Registry.FindByPath(kWall)->Id, AssetId{ 0xbb });
    EXPECT_EQ(m.Registry.FindById(AssetId{ 0xcc }), nullptr);

    ASSERT_TRUE(m.Registry.Register(Texture(m.Engine, "asset://wall.png", "engine")));
    const AssetId id = AssetIdOfPath(kWall);
    for (const AssetRecord* record : m.Registry.HoldersOf(kWall))
        EXPECT_EQ(record->Id, id);
    ASSERT_NE(m.Registry.FindById(id), nullptr);
    EXPECT_EQ(TextAt(m.Registry, kWall), "mod");
}

TEST(AssetMounts, AnEarlierMountThatRegistersLateMayNotTakeAnotherMountsId)
{
    MountedRegistry m;
    ASSERT_TRUE(m.Registry.Register(Texture(m.Mod, "asset://wall.png", "mod", AssetId{ 0xcc })));
    ASSERT_TRUE(m.Registry.Register(Texture(m.Mod, "asset://door.png", "door", AssetId{ 0xdd })));

    EXPECT_FALSE(m.Registry.Register(Texture(m.Game, "asset://wall.png", "game", AssetId{ 0xdd })));
    EXPECT_EQ(m.Registry.FindById(AssetId{ 0xcc })->Path, kWall);
    EXPECT_EQ(m.Registry.HoldersOf(kWall).size(), 1u);
}

TEST(AssetMounts, AMountThatWasNeverAddedHoldsNothing)
{
    MountedRegistry m;
    EXPECT_FALSE(m.Registry.Register(Texture(ContentMountId{ 4 }, "asset://wall.png", "nowhere")));
    EXPECT_FALSE(m.Registry.Contains(kWall));
}

TEST(AssetMounts, OneMountHoldsAPathOnce)
{
    MountedRegistry m;
    ASSERT_TRUE(m.Registry.Register(Texture(m.Game, "asset://wall.png", "first")));
    EXPECT_FALSE(m.Registry.Register(Texture(m.Game, "asset://wall.png", "second")));
    EXPECT_EQ(TextAt(m.Registry, kWall), "first");
}

// A level that names the base game's wall by id finds the mod's.
TEST(AssetMounts, AReplacementGoesByTheIdOfWhatItReplaces)
{
    MountedRegistry m;
    ASSERT_TRUE(m.Registry.Register(Texture(m.Game, "asset://wall.png", "game", AssetId{ 0xaa })));
    ASSERT_TRUE(m.Registry.Register(Texture(m.Mod, "asset://wall.png", "mod", AssetId{ 0xbb })));

    const AssetRecord* named = m.Registry.FindById(AssetId{ 0xaa });
    ASSERT_NE(named, nullptr);
    EXPECT_EQ(named->Mount, m.Mod);
    EXPECT_EQ(m.Registry.FindById(AssetId{ 0xbb }), nullptr);

    EXPECT_TRUE(m.Registry.AssignIdFromMount(kWall, AssetId{ 0xbb }, m.Mod));
    EXPECT_EQ(m.Registry.FindByPath(kWall)->Id, AssetId{ 0xaa });
    EXPECT_TRUE(m.Registry.AssignIdFromMount(kWall, AssetId{ 0xcc }, m.Game));
    EXPECT_EQ(m.Registry.FindByPath(kWall)->Id, AssetId{ 0xcc });
}

TEST(AssetMounts, AReplacementMadeByIdFollowsARename)
{
    MountedRegistry m;
    ASSERT_TRUE(m.Registry.Register(Texture(m.Game, "asset://stone_wall.png", "game", AssetId{ 0xaa })));
    AssetRecord replacement = Texture(m.Mod, "asset://wall.png", "mod");
    replacement.Overrides = AssetId{ 0xaa };
    ASSERT_TRUE(m.Registry.Register(replacement));

    EXPECT_EQ(TextAt(m.Registry, "asset://stone_wall.png"), "mod");
    EXPECT_EQ(m.Registry.FindByPath(kWall), nullptr);
}

TEST(AssetMounts, AReplacementWhoseTargetIsGoneStandsAtItsOwnPath)
{
    MountedRegistry m;
    AssetRecord replacement = Texture(m.Mod, "asset://wall.png", "mod");
    replacement.Overrides = AssetId{ 0xaa };
    ASSERT_TRUE(m.Registry.Register(replacement));
    EXPECT_EQ(TextAt(m.Registry, kWall), "mod");
}

// Ids travel in saves and over the network: which asset one names must not
// depend on what else is mounted.
TEST(AssetMounts, AnIdAnotherMountsAssetHasIsRefused)
{
    MountedRegistry m;
    ASSERT_TRUE(m.Registry.Register(Texture(m.Game, "asset://wall.png", "game", AssetId{ 0xaa })));
    EXPECT_FALSE(m.Registry.Register(Texture(m.Mod, "asset://door.png", "mod", AssetId{ 0xaa })));
    EXPECT_FALSE(m.Registry.Contains("asset://door.png"));
    EXPECT_EQ(m.Registry.FindById(AssetId{ 0xaa })->Path, kWall);
}

TEST(AssetMounts, AnAssetIsNotReplacedByOneOfAnotherKind)
{
    MountedRegistry m;
    ASSERT_TRUE(m.Registry.Register(Texture(m.Game, "asset://wall.png", "game")));
    AssetRecord material = Texture(m.Mod, "asset://wall.png", "mod");
    material.Type = AssetType::Material;
    EXPECT_FALSE(m.Registry.Register(material));
    EXPECT_EQ(TextAt(m.Registry, kWall), "game");
    EXPECT_EQ(m.Registry.HoldersOf(kWall).size(), 1u);
}

TEST(AssetMounts, DroppingAReplacementReadsWhatItReplacedAgain)
{
    MountedRegistry m;
    ASSERT_TRUE(m.Registry.Register(Texture(m.Game, "asset://wall.png", "game", AssetId{ 0xaa })));
    ASSERT_TRUE(m.Registry.Register(Texture(m.Mod, "asset://wall.png", "mod")));

    ASSERT_TRUE(m.Registry.Unregister(kWall, m.Mod));
    EXPECT_EQ(TextAt(m.Registry, kWall), "game");
    EXPECT_EQ(TextAt(m.Registry, m.Registry.FindById(AssetId{ 0xaa })->Path), "game");

    ASSERT_TRUE(m.Registry.Unregister(kWall, m.Game));
    EXPECT_EQ(m.Registry.FindByPath(kWall), nullptr);
    EXPECT_EQ(m.Registry.FindById(AssetId{ 0xaa }), nullptr);
}

TEST(AssetMounts, DroppingWhatIsReplacedLeavesWhatIsRead)
{
    MountedRegistry m;
    ASSERT_TRUE(m.Registry.Register(Texture(m.Game, "asset://wall.png", "game", AssetId{ 0xaa })));
    ASSERT_TRUE(m.Registry.Register(Texture(m.Mod, "asset://wall.png", "mod", AssetId{ 0xbb })));

    EXPECT_FALSE(m.Registry.Unregister(kWall, m.Engine));
    ASSERT_TRUE(m.Registry.Unregister(kWall, m.Game));
    EXPECT_EQ(TextAt(m.Registry, kWall), "mod");
}

// An editor moves the file of an asset a later mount replaces; the next start
// would find the same.
TEST(AssetMounts, ARenamedAssetTakesItsIdFromWhatReplacedIt)
{
    MountedRegistry m;
    ASSERT_TRUE(m.Registry.Register(Texture(m.Game, "asset://wall.png", "game", AssetId{ 0xaa })));
    ASSERT_TRUE(m.Registry.Register(Texture(m.Mod, "asset://wall.png", "mod", AssetId{ 0xbb })));

    ASSERT_TRUE(m.Registry.Unregister(kWall, m.Game));
    ASSERT_TRUE(m.Registry.Register(Texture(m.Game, "asset://stone.png", "game", AssetId{ 0xaa })));

    EXPECT_EQ(m.Registry.FindById(AssetId{ 0xaa })->Path, "asset://stone.png");
    EXPECT_EQ(m.Registry.FindById(AssetId{ 0xbb })->Path, kWall);
}

TEST(AssetMounts, AnIdLearnedAfterRegisteringIsKeptForWhenItDecides)
{
    MountedRegistry m;
    ASSERT_TRUE(m.Registry.Register(Texture(m.Game, "asset://wall.png", "game", AssetId{ 0xaa })));
    ASSERT_TRUE(m.Registry.Register(Texture(m.Mod, "asset://wall.png", "mod")));
    ASSERT_TRUE(m.Registry.AssignIdFromMount(kWall, AssetId{ 0xbb }, m.Mod));

    EXPECT_EQ(m.Registry.FindByPath(kWall)->Id, AssetId{ 0xaa });
    ASSERT_TRUE(m.Registry.Unregister(kWall, m.Game));
    EXPECT_EQ(m.Registry.FindByPath(kWall)->Id, AssetId{ 0xbb });
}

TEST(AssetMounts, DroppingAMiddleMountsAssetLeavesTheOnesAroundIt)
{
    MountedRegistry m;
    ASSERT_TRUE(m.Registry.Register(Texture(m.Engine, "asset://wall.png", "engine")));
    ASSERT_TRUE(m.Registry.Register(Texture(m.Game, "asset://wall.png", "game")));
    ASSERT_TRUE(m.Registry.Register(Texture(m.Mod, "asset://wall.png", "mod")));

    ASSERT_TRUE(m.Registry.Unregister(kWall, m.Game));
    EXPECT_EQ(TextAt(m.Registry, kWall), "mod");
    ASSERT_TRUE(m.Registry.Unregister(kWall, m.Mod));
    EXPECT_EQ(TextAt(m.Registry, kWall), "engine");
}

// A staging task holds a copy of its record while the registry changes.
TEST(AssetMounts, ACopiedRecordIsReadableAfterTheRegistryDropsIt)
{
    MountedRegistry m;
    ASSERT_TRUE(m.Registry.Register(Texture(m.Game, "asset://wall.png", "game")));
    const AssetRecord copy = *m.Registry.FindByPath(kWall);
    ASSERT_TRUE(m.Registry.Unregister(kWall));

    std::vector<std::byte> bytes;
    std::string why;
    EXPECT_TRUE(ReadAssetBytes(copy, bytes, why));
    EXPECT_EQ(bytes.size(), 4u);
}

TEST(AssetMounts, AFileBelongsToTheInnermostMountThatHoldsIt)
{
    MountedRegistry m;
    const ContentMountId nested = m.Registry.AddMount("/content/game/addons/").value();
    EXPECT_EQ(m.Registry.AddMount("/content/game/addons"), nested);

    EXPECT_EQ(m.Registry.MountHolding("/content/game/wall.png"), m.Game);
    EXPECT_EQ(m.Registry.MountHolding("/content/game/addons/wall.png"), nested);
    EXPECT_EQ(m.Registry.MountHolding("/content/game2/wall.png"), kNoMount);
    EXPECT_EQ(m.Registry.MountHolding("/content/engine"), m.Engine);
}

TEST(AssetMounts, ThereAreOnlySoManyAndTheEarlierOnesStand)
{
    MountedRegistry m;
    while (m.Registry.Mounts().size() <= kMaxContentMounts)
        ASSERT_NE(m.Registry.AddMount("/content/mod" + std::to_string(m.Registry.Mounts().size())), std::nullopt);
    EXPECT_EQ(m.Registry.AddMount("/content/one-more"), std::nullopt);
    EXPECT_EQ(m.Registry.Mounts().size(), kMaxContentMounts + 1) << "kNoMount's place and 256 more";
    EXPECT_EQ(m.Registry.AddMount("/content/game"), m.Game);
}

// A game's shared package lists what its client package holds: a mod's asset goes by the same id with either.
TEST(AssetMounts, ALaterMountGoesByTheIdOfTheAssetAnEarlierOneOnlyLists)
{
    MountedRegistry m;
    ASSERT_TRUE(m.Registry.RegisterListed(Texture(m.Game, "asset://wall.png", "listed", AssetId{ 0xc1 })));
    AssetRecord replacement = Texture(m.Mod, "asset://mine/wall.png", "mod");
    replacement.Overrides = AssetId{ 0xc1 };
    ASSERT_TRUE(m.Registry.Register(replacement));

    EXPECT_EQ(TextAt(m.Registry, kWall), "mod");
    EXPECT_EQ(m.Registry.FindByPath(kWall)->Id, AssetId{ 0xc1 });
    EXPECT_FALSE(m.Registry.Contains("asset://mine/wall.png"));

    ASSERT_TRUE(m.Registry.Unregister(kWall));
    EXPECT_EQ(TextAt(m.Registry, kWall), "listed");
}
