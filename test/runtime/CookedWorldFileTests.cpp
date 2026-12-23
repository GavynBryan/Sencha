#include <core/assets/AssetRef.h>
#include <core/serialization/HashedChunkFile.h>
#include <zone/CookedWorldFile.h>
#include <zone/WorldPartitionManifest.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace
{
WorldPartitionManifest TwoZones()
{
    WorldPartitionManifest world;
    world.Name = "Halls";
    for (const std::uint64_t id : { 0xa1u, 0xa2u })
    {
        ZoneHeader zone;
        zone.Id = ZoneId{ id };
        zone.Bounds = Aabb3d::FromMinMax(Vec3d{ 0, 0, 0 }, Vec3d{ 1, 1, 1 });
        zone.CookedSceneRef = { .Type = AssetType::Scene, .Path = "asset://levels/" + std::to_string(id) + ".smap" };
        world.Zones.push_back(zone);
    }
    world.StartZone = ZoneId{ 0xa2 };
    return world;
}

std::vector<std::byte> FileOf(std::uint32_t version, std::string_view manifest)
{
    HashedChunkFileWriter chunks(kCookedWorldFileMagic, version);
    chunks.Chunk(kCookedWorldChunkManifest, 1, [&] {
        return chunks.Writer().WriteBytes(manifest.data(), static_cast<std::streamsize>(manifest.size()));
    });
    return chunks.Finish(kCookedWorldChunkHash);
}

std::string RefusalOf(std::span<const std::byte> bytes)
{
    WorldPartitionManifest world;
    std::string error;
    EXPECT_FALSE(DecodeCookedWorld(bytes, world, &error));
    EXPECT_TRUE(world.Zones.empty()) << "a refused file hands nothing over";
    return error;
}
} // namespace

TEST(CookedWorldFile, TheWorldComesBackAsItWasGivenAndIsWrittenTheSameEachTime)
{
    const std::vector<std::byte> bytes = EncodeCookedWorld(TwoZones());
    WorldPartitionManifest world;
    std::string error;
    ASSERT_TRUE(DecodeCookedWorld(bytes, world, &error)) << error;
    EXPECT_EQ(world.Name, "Halls");
    EXPECT_EQ(world.StartZone, ZoneId{ 0xa2 });
    ASSERT_EQ(world.Zones.size(), 2u);
    EXPECT_EQ(world.Zones[1].CookedSceneRef.Path, "asset://levels/162.smap");
    EXPECT_EQ(EncodeCookedWorld(world), bytes);
}

TEST(CookedWorldFile, AnotherVersionIsRefusedAndSaysToCookAgain)
{
    const std::string error = RefusalOf(FileOf(kCookedWorldFormatVersion + 1, R"({ "format_version": 1 })"));
    EXPECT_NE(error.find("cook the world again"), std::string::npos) << error;
}

TEST(CookedWorldFile, EveryTruncationAndEveryByteFlipIsRefused)
{
    const std::vector<std::byte> bytes = EncodeCookedWorld(TwoZones());
    for (std::size_t length = 0; length < bytes.size(); ++length)
        EXPECT_FALSE(RefusalOf(std::span(bytes).first(length)).empty()) << "cut to " << length;
    for (std::size_t i = 0; i < bytes.size(); ++i)
    {
        std::vector<std::byte> corrupt = bytes;
        corrupt[i] ^= std::byte{ 0xFF };
        EXPECT_FALSE(RefusalOf(corrupt).empty()) << "flip at " << i;
    }
}

TEST(CookedWorldFile, AManifestThatIsMissingOrWrongIsRefusedWithTheReason)
{
    HashedChunkFileWriter none(kCookedWorldFileMagic, kCookedWorldFormatVersion);
    EXPECT_NE(RefusalOf(none.Finish(kCookedWorldChunkHash)).find("not JSON"), std::string::npos);
    EXPECT_NE(RefusalOf(FileOf(kCookedWorldFormatVersion, "{")).find("not JSON"), std::string::npos);

    const std::string old = RefusalOf(FileOf(
        kCookedWorldFormatVersion, R"({ "format_version": 1, "cooked_world_scene": ".cooked/levels/world.smap" })"));
    EXPECT_NE(old.find("cooked_world_scene is not an asset reference"), std::string::npos) << old;
}
