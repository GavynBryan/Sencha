#include <gtest/gtest.h>

#include <core/assets/AssetId.h>
#include <core/assets/AssetRef.h>
#include <core/json/JsonParser.h>
#include <core/json/JsonStringify.h>
#include <zone/WorldPartitionManifest.h>

namespace
{

constexpr const char* CanonicalFixture = R"json(
{
  "format_version": 1,
  "name": "TestWorld",
  "start_zone": "00000000000000a1",
  "regions": [
    { "id": "00000000000000b1", "name": "Chozo Ruins" }
  ],
  "zones": [
    {
      "id": "00000000000000a1",
      "name": "Hub Room",
      "region": "00000000000000b1",
      "scene": "levels/hub_room.level.json",
      "bounds": { "min": [-8.0, 0.0, -8.0], "max": [8.0, 4.0, 8.0] },
      "bounds_overridden": false
    },
    {
      "id": "00000000000000a2",
      "name": "East Hall",
      "region": "00000000000000b1",
      "scene": "levels/east_hall.level.json",
      "bounds": { "min": [8.0, 0.0, -4.0], "max": [24.0, 4.0, 4.0] },
      "bounds_overridden": true
    }
  ],
  "transitions": [
    {
      "id": "00000000000000c1",
      "from": "00000000000000a1",
      "to": "00000000000000a2",
      "topology": "doorway",
      "one_way": false
    }
  ]
}
)json";

WorldPartitionManifest ParseFixture(const char* text)
{
    const auto json = JsonParse(text);
    EXPECT_TRUE(json.has_value());
    std::string error;
    const auto manifest = ReadWorldPartitionManifest(*json, &error);
    EXPECT_TRUE(manifest.has_value()) << error;
    return *manifest;
}

std::optional<WorldPartitionManifest> TryParse(const char* text, std::string* error)
{
    const auto json = JsonParse(text);
    EXPECT_TRUE(json.has_value());
    return ReadWorldPartitionManifest(*json, error);
}

} // namespace

TEST(WorldPartitionManifest, ManifestJsonRoundTrip)
{
    WorldPartitionManifest first = ParseFixture(CanonicalFixture);
    first.Transitions.clear();

    const JsonValue written = WriteWorldPartitionManifest(first);
    std::string error;
    const auto second = ReadWorldPartitionManifest(written, &error);

    ASSERT_TRUE(second.has_value()) << error;
    EXPECT_EQ(JsonStringify(WriteWorldPartitionManifest(*second)), JsonStringify(written));
    EXPECT_EQ(first.Name, "TestWorld");
    ASSERT_EQ(second->Zones.size(), 2u);
    EXPECT_EQ(second->Zones[0].Name, "Hub Room");
    EXPECT_EQ(second->Zones[1].BoundsOverridden, true);
    EXPECT_TRUE(second->Transitions.empty());
}

TEST(WorldPartitionManifest, ReadRejectsUnsupportedFormatVersion)
{
    std::string error;
    const auto manifest = TryParse(R"({ "format_version": 5 })", &error);

    EXPECT_FALSE(manifest.has_value());
    EXPECT_NE(error.find("format_version"), std::string::npos);
    EXPECT_NE(error.find('5'), std::string::npos);
}

TEST(WorldPartitionManifest, ReadRejectsMalformedZoneId)
{
    std::string error;
    const auto manifest = TryParse(R"json(
    {
      "format_version": 1,
      "zones": [
        { "id": "not-hex", "bounds": { "min": [0,0,0], "max": [1,1,1] } }
      ]
    })json", &error);

    EXPECT_FALSE(manifest.has_value());
    EXPECT_EQ(error, "zones[0].id is malformed");
}

TEST(WorldPartitionManifest, ReadRejectsTheZoneIdsSceneLevelsAndWorldScenesHold)
{
    for (const char* reserved : { "0000000000000001", "0000000000000002" })
    {
        std::string error;
        const std::string text = std::string(R"json({ "format_version": 1, "zones": [ { "id": ")json") + reserved
            + R"json(", "bounds": { "min": [0,0,0], "max": [1,1,1] } } ] })json";
        const auto manifest = TryParse(text.c_str(), &error);
        EXPECT_FALSE(manifest.has_value()) << reserved;
        EXPECT_EQ(error, "zones[0].id is reserved") << reserved;
    }
}

TEST(WorldPartitionManifest, ReadRejectsUnknownTopology)
{
    std::string error;
    const auto manifest = TryParse(R"json(
    {
      "format_version": 1,
      "transitions": [
        {
          "id": "00000000000000c1",
          "from": "00000000000000a1",
          "to": "00000000000000a2",
          "topology": "wormhole"
        }
      ]
    })json", &error);

    EXPECT_FALSE(manifest.has_value());
    EXPECT_EQ(error, "transitions[0].topology is unknown");
}

TEST(WorldPartitionManifest, ReadRejectsMissingBounds)
{
    std::string error;
    const auto manifest = TryParse(R"json(
    {
      "format_version": 1,
      "zones": [
        { "id": "00000000000000a1" }
      ]
    })json", &error);

    EXPECT_FALSE(manifest.has_value());
    EXPECT_EQ(error, "zones[0].bounds is missing");
}

TEST(WorldPartitionManifest, ReadIgnoresUnknownKeys)
{
    const WorldPartitionManifest baseline = ParseFixture(CanonicalFixture);

    const auto json = JsonParse(CanonicalFixture);
    ASSERT_TRUE(json.has_value());
    JsonValue augmented = *json;
    augmented.AsObject().emplace_back("future_field", JsonValue{ "ignored" });
    augmented.AsObject()[3].second.AsArray()[0].AsObject().emplace_back("streaming_hint", JsonValue{ 4.0 });

    std::string error;
    const auto manifest = ReadWorldPartitionManifest(augmented, &error);

    ASSERT_TRUE(manifest.has_value()) << error;
    EXPECT_EQ(JsonStringify(WriteWorldPartitionManifest(*manifest)), JsonStringify(WriteWorldPartitionManifest(baseline)));
}

TEST(WorldPartitionManifest, ReadAcceptsMissingOptionals)
{
    std::string error;
    const auto manifest = TryParse(R"json(
    {
      "format_version": 1,
      "name": "Sparse",
      "zones": [
        {
          "id": "00000000000000a1",
          "region": "00000000000000b1",
          "scene": "levels/a.level.json",
          "bounds": { "min": [0,0,0], "max": [1,1,1] }
        }
      ],
      "transitions": [
        {
          "id": "00000000000000c1",
          "from": "00000000000000a1",
          "to": "00000000000000a1"
        }
      ]
    })json", &error);

    ASSERT_TRUE(manifest.has_value()) << error;
    EXPECT_FALSE(manifest->StartZone.IsValid());
    EXPECT_FALSE(manifest->Transitions[0].Flags.OneWay);
    EXPECT_FALSE(manifest->Zones[0].BoundsOverridden);
}

TEST(WorldPartitionManifest, WriteOmitsEmptyCookedFields)
{
    const WorldPartitionManifest manifest = ParseFixture(CanonicalFixture);
    const std::string text = JsonStringify(WriteWorldPartitionManifest(manifest));

    EXPECT_EQ(text.find("cooked_scene"), std::string::npos);
    EXPECT_EQ(text.find("cooked_collision"), std::string::npos);
    EXPECT_EQ(text.find("content_hash"), std::string::npos);
}

TEST(WorldPartitionManifest, ReadParsesButDoesNotValidate)
{
    std::string error;
    const auto manifest = TryParse(R"json(
    {
      "format_version": 1,
      "zones": [
        {
          "id": "00000000000000a1",
          "scene": "levels/a.level.json",
          "bounds": { "min": [0,0,0], "max": [1,1,1] }
        }
      ],
      "transitions": [
        {
          "id": "00000000000000c1",
          "from": "00000000000000a1",
          "to": "00000000000000ff"
        }
      ]
    })json", &error);

    ASSERT_TRUE(manifest.has_value()) << error;
    EXPECT_EQ(manifest->Transitions[0].To, ZoneId{ 0xff });
}

TEST(WorldPartitionManifest, WriterDoesNotPersistLegacyTransitions)
{
    WorldPartitionManifest manifest = ParseFixture(CanonicalFixture);
    ASSERT_EQ(manifest.Transitions.size(), 1u);
    const std::string text = JsonStringify(WriteWorldPartitionManifest(manifest));
    EXPECT_EQ(text.find("transitions"), std::string::npos);
}

TEST(WorldPartitionManifest, EndpointAndDebugMapsRoundTrip)
{
    WorldPartitionManifest manifest = ParseFixture(CanonicalFixture);
    manifest.Transitions.clear();
    DockEndpoint dock{
        .Id = DockId{ 0xd1 },
        .OwnerZone = ZoneId{ 0xa1 },
        .OtherZone = ZoneId{ 0xa2 },
        .Side = DockSide::A,
        .Frame = ApertureFrame{ .Origin = { 8, 2, 0 }, .Normal = { 1, 0, 0 }, .Right = { 0, 0, 1 },
                                .Up = { 0, 1, 0 }, .HalfExtents = { 2, 3 } },
        .Directions = 3,
    };
    DockEndpoint reverse = dock;
    reverse.OwnerZone = ZoneId{ 0xa2 };
    reverse.OtherZone = ZoneId{ 0xa1 };
    reverse.Side = DockSide::B;
    reverse.Frame.Normal = -dock.Frame.Normal;
    reverse.Frame.Right = -dock.Frame.Right;
    manifest.Zones[0].Docks.push_back(dock);
    manifest.Zones[1].Docks.push_back(reverse);
    manifest.DockDebugMap.push_back({ DockId{ 0xd1 }, 0x42 });

    LinkEndpoint link{
        .Id = LinkId{ 0xe1 },
        .OwnerZone = ZoneId{ 0xa1 },
        .OtherZone = ZoneId{ 0xa2 },
        .Side = DockSide::A,
        .Kind = 0,
        .Directions = 1,
    };
    LinkEndpoint reverseLink = link;
    reverseLink.OwnerZone = ZoneId{ 0xa2 };
    reverseLink.OtherZone = ZoneId{ 0xa1 };
    reverseLink.Side = DockSide::B;
    manifest.Zones[0].Links.push_back(link);
    manifest.Zones[1].Links.push_back(reverseLink);
    manifest.LinkDebugMap.push_back({ LinkId{ 0xe1 }, 0x43 });

    const JsonValue written = WriteWorldPartitionManifest(manifest);
    std::string error;
    const auto reread = ReadWorldPartitionManifest(written, &error);
    ASSERT_TRUE(reread.has_value()) << error;
    EXPECT_EQ(JsonStringify(WriteWorldPartitionManifest(*reread)), JsonStringify(written));
}

TEST(WorldPartitionManifest, LinkApertureFramesRoundTripAndAreAllOrNothing)
{
    WorldPartitionManifest manifest = ParseFixture(CanonicalFixture);
    manifest.Transitions.clear();
    LinkEndpoint link{
        .Id = LinkId{ 0xe1 },
        .OwnerZone = ZoneId{ 0xa1 },
        .OtherZone = ZoneId{ 0xa1 },
        .Side = DockSide::A,
        .Aperture = ApertureFrame{ .Origin = { 1, 2, 3 }, .Normal = { 0, 0, -1 }, .Right = { 1, 0, 0 },
                                   .Up = { 0, 1, 0 }, .HalfExtents = { 0.5f, 1.5f } },
    };
    LinkEndpoint other = link;
    other.Side = DockSide::B;
    other.Aperture->Origin = { 6, 2, 3 };
    manifest.Zones[0].Links = { link, other };

    const JsonValue written = WriteWorldPartitionManifest(manifest);
    std::string error;
    const auto reread = ReadWorldPartitionManifest(written, &error);
    ASSERT_TRUE(reread.has_value()) << error;
    EXPECT_EQ(JsonStringify(WriteWorldPartitionManifest(*reread)), JsonStringify(written));

    // An endpoint with some of a frame's keys and not the rest is malformed.
    std::string text = JsonStringify(written, false);
    const std::size_t up = text.find("\"up\"");
    ASSERT_NE(up, std::string::npos);
    text.replace(up, 4, "\"upp\"");
    const auto damaged = JsonParse(text);
    ASSERT_TRUE(damaged.has_value());
    EXPECT_FALSE(ReadWorldPartitionManifest(*damaged, &error).has_value());
}

// A dock endpoint's rectangle is one ApertureFrame in memory; on disk its keys
// stay where they always were, so cooked worlds read and write byte for byte.
TEST(WorldPartitionManifest, ADockEndpointKeepsItsKeysAndTheirOrder)
{
    WorldPartitionManifest manifest = ParseFixture(CanonicalFixture);
    manifest.Transitions.clear();
    manifest.Zones[0].Docks.push_back(DockEndpoint{
        .Id = DockId{ 0xd1 },
        .OwnerZone = ZoneId{ 0xa1 },
        .OtherZone = ZoneId{ 0xa2 },
        .Side = DockSide::A,
        .Frame = ApertureFrame{ .Origin = { 8, 2, 0 }, .Normal = { 1, 0, 0 }, .Right = { 0, 0, 1 },
                                .Up = { 0, 1, 0 }, .HalfExtents = { 2, 3 } },
        .Directions = 3,
    });
    const JsonValue written = WriteWorldPartitionManifest(manifest);
    const JsonValue* zones = written.Find("zones");
    ASSERT_NE(zones, nullptr);
    const JsonValue* docks = zones->AsArray()[0].Find("dock_endpoints");
    ASSERT_NE(docks, nullptr);
    const auto expected = JsonParse(R"({"id": "00000000000000d1", "owner_zone": "00000000000000a1",
        "other_zone": "00000000000000a2", "side": "a", "origin": [8, 2, 0], "normal": [1, 0, 0],
        "right": [0, 0, 1], "up": [0, 1, 0], "half_extents": [2, 3], "directions": 3})");
    ASSERT_TRUE(expected.has_value());
    EXPECT_EQ(JsonStringify(docks->AsArray()[0], false), JsonStringify(*expected, false));
}

TEST(WorldPartitionManifest, GraphStreamingRoundTripsPresentSubset)
{
    WorldPartitionManifest manifest = ParseFixture(CanonicalFixture);
    manifest.Transitions.clear();
    manifest.Graphs[0].Streaming.HopCount = 2;
    manifest.Graphs[0].Streaming.Radius = 250.0;
    manifest.Graphs[0].Streaming.NeighborLogicHops = 0;

    const JsonValue written = WriteWorldPartitionManifest(manifest);
    std::string error;
    const auto reread = ReadWorldPartitionManifest(written, &error);
    ASSERT_TRUE(reread.has_value()) << error;
    EXPECT_EQ(reread->Graphs[0].Streaming.HopCount, 2);
    EXPECT_EQ(reread->Graphs[0].Streaming.Radius, 250.0);
    EXPECT_EQ(reread->Graphs[0].Streaming.NeighborLogicHops, 0);
    EXPECT_FALSE(reread->Graphs[0].Streaming.ResidentZoneCap.has_value());
    EXPECT_EQ(JsonStringify(WriteWorldPartitionManifest(*reread)), JsonStringify(written));
}

TEST(WorldPartitionManifest, GraphStreamingOmittedWhenAllAbsent)
{
    // Legacy manifests carry no streaming key and load with every field
    // inherited; writing them back emits no streaming object.
    const WorldPartitionManifest manifest = ParseFixture(CanonicalFixture);
    EXPECT_EQ(manifest.Graphs[0].Streaming, GraphStreamingConfig{});

    const std::string text = JsonStringify(WriteWorldPartitionManifest(manifest));
    EXPECT_EQ(text.find("streaming"), std::string::npos);
}

TEST(WorldPartitionManifest, LegacyGraphVocabularyReadsAndNewVocabularyWrites)
{
    const WorldPartitionManifest manifest = ParseFixture(CanonicalFixture);
    const std::string text = JsonStringify(WriteWorldPartitionManifest(manifest));

    EXPECT_NE(text.find("\"format_version\":4"), std::string::npos);
    EXPECT_NE(text.find("\"graphs\""), std::string::npos);
    EXPECT_NE(text.find("\"graph\""), std::string::npos);
    EXPECT_EQ(text.find("\"regions\""), std::string::npos);
    EXPECT_EQ(text.find("\"region\""), std::string::npos);
}

TEST(WorldPartitionManifest, VersionTwoOwnershipSchemaIsRejected)
{
    std::string error;
    const auto manifest = TryParse(R"json(
    {
      "format_version": 2,
      "graphs": [{ "id": "00000000000000b1", "name": "Graph" }],
      "zones": [{
        "id": "00000000000000a1",
        "graph": "00000000000000b1",
        "bounds": { "min": [-2,-3,-4], "max": [5,6,7] }
      }]
    })json", &error);

    EXPECT_FALSE(manifest.has_value());
    EXPECT_NE(error.find("format_version"), std::string::npos);
}

TEST(WorldPartitionManifest, ReadRejectsMalformedGraphStreaming)
{
    std::string error;
    const auto manifest = TryParse(R"json(
    {
      "format_version": 1,
      "regions": [
        { "id": "00000000000000b1", "streaming": { "hop_count": "two" } }
      ]
    })json", &error);

    EXPECT_FALSE(manifest.has_value());
    EXPECT_EQ(error, "regions[0].streaming.hop_count must be a 32-bit integer");
}

// A world document states its own id, and keeps it through a save.
TEST(WorldPartitionManifest, TheIdAWorldStatesSurvivesASave)
{
    WorldPartitionManifest first = ParseFixture(CanonicalFixture);
    first.Transitions.clear();
    first.Id = AssetId{ 0x5eedull };

    std::string error;
    const auto second = ReadWorldPartitionManifest(WriteWorldPartitionManifest(first), &error);
    ASSERT_TRUE(second.has_value()) << error;
    EXPECT_EQ(second->Id, first.Id);

    auto malformed = JsonParse(R"({"format_version": 4, "id": "5EED"})");
    ASSERT_TRUE(malformed.has_value());
    EXPECT_FALSE(ReadWorldPartitionManifest(*malformed, &error).has_value());
}

// Where people read zones and graphs -- the breadcrumb, a choice of link
// target, a problem -- each is told apart by what it shows, and a choice made
// by what it showed finds the one it meant.
namespace
{
ZoneHeader Zone(std::uint64_t id, std::string name, Aabb3d bounds = {})
{
    ZoneHeader zone;
    zone.Id = ZoneId{ id };
    zone.Name = std::move(name);
    zone.Bounds = bounds;
    return zone;
}
} // namespace

TEST(WorldPartitionDisplayName, ZonesSharingANameAreToldApartAndFoundAgain)
{
    WorldPartitionManifest manifest;
    manifest.Zones = { Zone(0x1, "New Zone"), Zone(0x2, "New Zone"), Zone(0x3, "Hall"), Zone(0x4, "") };

    const std::string first = ZoneDisplayName(manifest, ZoneId{ 0x1 });
    const std::string second = ZoneDisplayName(manifest, ZoneId{ 0x2 });
    EXPECT_NE(first, second);
    EXPECT_TRUE(first.starts_with("New Zone")) << first;
    EXPECT_EQ(ZoneDisplayName(manifest, ZoneId{ 0x3 }), "Hall") << "a name of its own shows as it is";
    EXPECT_EQ(ZoneDisplayName(manifest, ZoneId{ 0x4 }), ZoneIdToString(ZoneId{ 0x4 }));
    EXPECT_TRUE(ZoneDisplayName(manifest, ZoneId{ 0x9 }).starts_with("missing"));

    EXPECT_EQ(ZoneDisplayedAs(manifest, second), ZoneId{ 0x2 });
    EXPECT_EQ(ZoneDisplayedAs(manifest, "Hall"), ZoneId{ 0x3 });
    EXPECT_FALSE(ZoneDisplayedAs(manifest, "New Zone").has_value()) << "a shared bare name names neither";
}

TEST(WorldPartitionDisplayName, TheInnermostZoneHoldsAPointWhereZonesOverlap)
{
    WorldPartitionManifest manifest;
    manifest.Zones = { Zone(0x1, "Outer", Aabb3d(Vec3d(-10, -10, -10), Vec3d(10, 10, 10))),
                       Zone(0x2, "Inner", Aabb3d(Vec3d(-1, -1, -1), Vec3d(1, 1, 1))) };
    ASSERT_NE(InnermostZoneAt(manifest, Vec3d(0, 0, 0)), nullptr);
    EXPECT_EQ(InnermostZoneAt(manifest, Vec3d(0, 0, 0))->Id, ZoneId{ 0x2 });
    EXPECT_EQ(InnermostZoneAt(manifest, Vec3d(5, 0, 0))->Id, ZoneId{ 0x1 });
    EXPECT_EQ(InnermostZoneAt(manifest, Vec3d(50, 0, 0)), nullptr);
}

TEST(WorldPartitionManifest, PresentationLayersRoundTripOnTheWorldAndItsGraphs)
{
    WorldPartitionManifest first = ParseFixture(CanonicalFixture);
    ASSERT_FALSE(first.Graphs.empty());
    first.Presentation.Bloom.Enabled = true;
    first.Graphs[0].Presentation.Bloom.Intensity = 0.25f;

    std::string error;
    const auto second = ReadWorldPartitionManifest(WriteWorldPartitionManifest(first), &error);
    ASSERT_TRUE(second.has_value()) << error;
    EXPECT_EQ(second->Presentation, first.Presentation);
    EXPECT_EQ(second->Graphs[0].Presentation, first.Graphs[0].Presentation);
}

TEST(WorldPartitionManifest, ReadRejectsAnInvalidPresentationLayerNamingWhere)
{
    std::optional<JsonValue> json = JsonParse(CanonicalFixture);
    ASSERT_TRUE(json.has_value());
    JsonValue::Object bloom{ { "intensity", JsonValue(-1.0) } };
    json->AsObject().emplace_back("presentation", JsonValue(JsonValue::Object{ { "bloom", JsonValue(std::move(bloom)) } }));

    std::string error;
    EXPECT_FALSE(ReadWorldPartitionManifest(*json, &error).has_value());
    EXPECT_NE(error.find("presentation"), std::string::npos) << error;
}

TEST(WorldPartitionManifest, CookedScenesAreNamedByAssetReference)
{
    WorldPartitionManifest manifest = ParseFixture(CanonicalFixture);
    const AssetId id = AssetIdOfPath("asset://levels/hub.smap");
    manifest.CookedWorldSceneRef = { .Type = AssetType::Scene, .Path = "asset://levels/world.smap" };
    manifest.Zones[0].CookedSceneRef = { .Type = AssetType::Scene, .Path = "asset://levels/hub.smap", .Id = id };

    const WorldPartitionManifest read =
        ParseFixture(JsonStringify(WriteWorldPartitionManifest(manifest)).c_str());
    EXPECT_EQ(read.CookedWorldSceneRef.Type, AssetType::Scene);
    EXPECT_EQ(read.CookedWorldSceneRef.Path, "asset://levels/world.smap");
    EXPECT_EQ(read.Zones.at(0).CookedSceneRef.Type, AssetType::Scene);
    EXPECT_EQ(read.Zones.at(0).CookedSceneRef.Path, "asset://levels/hub.smap");
    EXPECT_EQ(read.Zones.at(0).CookedSceneRef.Id, id);
    EXPECT_FALSE(read.Zones.at(1).CookedSceneRef.IsValid());
}

TEST(WorldPartitionManifest, ACookedSceneNamedByAFilePathIsRefused)
{
    std::string error;
    EXPECT_FALSE(TryParse(R"json({ "format_version": 1, "cooked_world_scene": ".cooked/levels/world.smap" })json", &error)
                     .has_value());
    EXPECT_NE(error.find("cooked_world_scene is not an asset reference"), std::string::npos) << error;

    EXPECT_FALSE(TryParse(R"json({ "format_version": 1, "zones": [ { "id": "00000000000000a1",
        "bounds": { "min": [0,0,0], "max": [1,1,1] }, "cooked_scene": ".cooked/levels/hub.smap" } ] })json", &error)
                     .has_value());
    EXPECT_NE(error.find("cooked_scene is not an asset reference"), std::string::npos) << error;
}
