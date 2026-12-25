#include <assets/cook/CookedCache.h>
#include <core/assets/AssetRef.h>
#include <core/json/JsonValue.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <string>

namespace
{
    // Every AssetType that names a real asset kind. Unknown is excluded on
    // purpose: it is the "no type" sentinel and carries no round-trip
    // contract. A new asset type that is missing here still trips -Wswitch in
    // AssetTypeToString, which is the compile-time half of this guard.
    constexpr AssetType kNamedAssetTypes[] = {
        AssetType::StaticMesh,
        AssetType::Material,
        AssetType::Texture,
        AssetType::Scene,
        AssetType::Geometry,
        AssetType::Audio,
        AssetType::CompressedAudio,
        AssetType::Skeleton,
        AssetType::AnimationClip,
        AssetType::SkinnedMesh,
        AssetType::Collision,
        AssetType::ProbeVolume,
        AssetType::Data,
        AssetType::UiPackage,
        AssetType::Font,
        AssetType::Navigation,
        AssetType::Acoustics,
        AssetType::World,
    };

    CookedSourceEntry MakeEntry(std::string sourceRel,
                                std::string artifactRel,
                                AssetType type)
    {
        CookedSourceEntry entry;
        entry.SourceRelPath = std::move(sourceRel);
        entry.InputFingerprint = 0xabcdef0123456789ULL;
        entry.Artifacts.push_back(CookedArtifact{
            "asset://" + artifactRel, artifactRel, type, 77 });
        return entry;
    }
} // namespace

// A type whose name does not survive the mapping is silently written as
// "Unknown" and then rejected on read, so every named type must round trip.
TEST(AssetTypeName, EveryNamedTypeRoundTripsThroughItsString)
{
    for (const AssetType type : kNamedAssetTypes)
    {
        const std::string_view name = AssetTypeToString(type);
        EXPECT_NE(name, "Unknown")
            << "AssetType " << static_cast<uint16_t>(type) << " has no name";

        AssetType parsed = AssetType::Unknown;
        ASSERT_TRUE(AssetTypeFromString(name, parsed))
            << "name '" << name << "' does not parse back";
        EXPECT_EQ(parsed, type);
    }
}

// Catches a gap in the middle of the enum range as well as one at the end.
TEST(AssetTypeName, EveryNumberInTheRangeIsAKindExceptTheRetiredOne)
{
    // Bounded by the enum's own sentinel rather than by whichever value was
    // last when this was written, so adding a kind cannot slip past it.
    const auto end = static_cast<uint16_t>(AssetType::Count);
    constexpr uint16_t kRetired = 7;
    for (uint16_t raw = 0; raw <= end; ++raw)
    {
        AssetType type = AssetType::Unknown;
        const bool real = raw != 0 && raw != kRetired && raw != end;
        EXPECT_EQ(AssetTypeFromNumber(raw, type), real) << raw;
        EXPECT_EQ(type, real ? static_cast<AssetType>(raw) : AssetType::Unknown);
    }
}

TEST(AssetTypeName, UnknownHasNoNameAndUnnamedTextDoesNotParse)
{
    EXPECT_EQ(AssetTypeToString(AssetType::Unknown), "Unknown");

    AssetType parsed = AssetType::StaticMesh;
    EXPECT_FALSE(AssetTypeFromString("Unknown", parsed));
    EXPECT_FALSE(AssetTypeFromString("NotAnAssetType", parsed));
    EXPECT_FALSE(AssetTypeFromString("", parsed));
}

TEST(CookedCacheIndexAssetTypes, ProbeVolumeArtifactSurvivesRoundTrip)
{
    CookedCacheIndex index;
    index.Put(MakeEntry("levels/test.json",
                        ".cooked/levels/test/probes.sprobe",
                        AssetType::ProbeVolume));

    CookedCacheIndex parsed;
    std::string error;
    ASSERT_TRUE(CookedCacheIndex::FromJson(index.ToJson(), parsed, &error)) << error;

    const CookedSourceEntry* entry = parsed.Find("levels/test.json");
    ASSERT_NE(entry, nullptr);
    ASSERT_EQ(entry->Artifacts.size(), 1u);
    EXPECT_EQ(entry->Artifacts.front().Type, AssetType::ProbeVolume);
}

// An unreadable artifact type fails the whole index parse, not just its own
// entry, so one unnamed type discards every unrelated source with it and the
// next cook rebuilds the world.
TEST(CookedCacheIndexAssetTypes, ProbeVolumeEntryDoesNotDiscardUnrelatedSources)
{
    CookedCacheIndex index;
    index.Put(MakeEntry("meshes/crate.gltf",
                        ".cooked/meshes/crate.smesh",
                        AssetType::StaticMesh));
    index.Put(MakeEntry("levels/test.json",
                        ".cooked/levels/test/probes.sprobe",
                        AssetType::ProbeVolume));

    CookedCacheIndex parsed;
    std::string error;
    ASSERT_TRUE(CookedCacheIndex::FromJson(index.ToJson(), parsed, &error)) << error;

    EXPECT_EQ(parsed.Size(), 2u);
    EXPECT_NE(parsed.Find("meshes/crate.gltf"), nullptr);
    EXPECT_NE(parsed.Find("levels/test.json"), nullptr);
}
