#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <core/assets/AssetId.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <render/PresentationSettings.h>
#include <zone/WorldPartitionIds.h>
#include <zone/ZoneId.h>

class JsonValue;

// Whether a dock or link whose `directions` are DockDirection bits carries a
// traveller that enters at side `entered` through to the other side.
[[nodiscard]] constexpr bool LetsTravellerIn(DockSide entered, uint32_t directions)
{
    return (directions & (entered == DockSide::A ? 1u : 2u)) != 0;
}
// The same for a traveller coming out of the `left` side.
[[nodiscard]] constexpr bool LetsTravellerOut(DockSide left, uint32_t directions)
{
    return LetsTravellerIn(left == DockSide::A ? DockSide::B : DockSide::A, directions);
}

struct DockEndpoint
{
    DockId Id{};
    ZoneId OwnerZone{};
    ZoneId OtherZone{};
    DockSide Side = DockSide::A;
    // This side's view of the dock's one rectangle: its normal points into the
    // other zone, the opposite of a link aperture's front, so it is not an
    // input to ApertureMapping or CrossAperture.
    ApertureFrame Frame{ .HalfExtents = Vec2d{ 1.0f, 1.5f } };
    uint32_t Directions = 3;

    friend bool operator==(const DockEndpoint&, const DockEndpoint&) = default;
};

// A same-zone link puts both of its endpoints in one zone, told apart by Side.
struct LinkEndpoint
{
    LinkId Id;
    ZoneId OwnerZone;
    ZoneId OtherZone;
    DockSide Side = DockSide::A;
    uint32_t Kind = 0;
    uint32_t Directions = 3;
    // This side's aperture; absent on a link that is a demand edge only.
    std::optional<ApertureFrame> Aperture{};

    friend bool operator==(const LinkEndpoint&, const LinkEndpoint&) = default;
};

struct DockDebugRecord
{
    DockId Id;
    uint64_t AuthoredEntity = 0;

    friend bool operator==(const DockDebugRecord&, const DockDebugRecord&) = default;
};

struct LinkDebugRecord
{
    LinkId Id;
    uint64_t AuthoredEntity = 0;

    friend bool operator==(const LinkDebugRecord&, const LinkDebugRecord&) = default;
};

enum class TransitionTopology : uint8_t
{
    Seam,       // contiguous geometry, no visual break
    Doorway,    // authored opening (a door)
    Teleport,   // discontinuous; no geometric relationship implied
};

struct TransitionFlags
{
    bool OneWay = false;

    friend bool operator==(const TransitionFlags&, const TransitionFlags&) = default;
};

// Per-graph overrides of the streaming demand shape. Each field optional:
// absent inherits the world/global base (EngineRuntimeConfig). Graph versus
// radius character is derived from the values: Radius == 0 is graph-only.
struct GraphStreamingConfig
{
    std::optional<int32_t> HopCount;        // >= 0
    std::optional<double>  Radius;          // finite, >= 0
    std::optional<int32_t> ResidentZoneCap; // >= 1
    std::optional<int32_t> NeighborLogicHops; // >= 0

    friend bool operator==(const GraphStreamingConfig&,
                           const GraphStreamingConfig&) = default;
};

struct GraphRecord
{
    GraphId              Id{};
    std::string          Name{};
    GraphStreamingConfig Streaming{};
    PresentationSettingsLayer Presentation{};

    friend bool operator==(const GraphRecord&, const GraphRecord&) = default;
};

struct ZoneHeader
{
    ZoneId      Id{};
    std::string Name{};
    GraphId    Graph{};                   // exactly one, validated
    std::string SceneRef{};                // project-relative authored scene path
    Aabb3d      Bounds{};
    bool        BoundsOverridden = false;

    // Cooked-manifest-only fields; zero/empty in authored manifests. The world cook
    // fills them; the runtime loading policy consumes them. The cooked scene is a
    // .smap, which carries the zone's collision cells itself.
    std::string CookedSceneRef{};
    uint64_t    CookedContentHash = 0;
    std::vector<DockEndpoint> Docks{};
    std::vector<LinkEndpoint> Links{};

    friend bool operator==(const ZoneHeader&, const ZoneHeader&) = default;
};

struct TransitionRecord
{
    TransitionId       Id;
    std::string        Name;   // optional; empty displays as "<From> -> <To>"
    ZoneId             From;
    ZoneId             To;
    TransitionTopology Topology = TransitionTopology::Doorway;
    TransitionFlags    Flags;
    // No content reference: an edge is topological. Content that realizes it
    // (a door) references the edge, never the reverse.

    friend bool operator==(const TransitionRecord&, const TransitionRecord&) = default;
};

struct WorldPartitionManifest
{
    // The world document's own id, as it states it (docs/assets/pipeline.md,
    // Decision A); invalid when it states none.
    AssetId     Id{};
    std::string Name;
    ZoneId      StartZone;   // optional; invalid means "not designated" (validation warns)
    // The world scene: authored global content loaded once at world start and
    // never streamed. A project-relative scene path like a zone's SceneRef;
    // empty means the world has none. It is not a zone: no id, no bounds, no
    // graph, no participation in the index or the demand policy.
    std::string WorldSceneRef;
    // Cooked-manifest-only, the ZoneHeader pair's world-scene counterpart:
    // zero/empty in authored manifests, filled by the world cook, consumed by
    // the runtime's world-start load.
    std::string CookedWorldSceneRef;
    uint64_t    CookedWorldContentHash = 0;
    // The world's layer, between the game's and a graph's.
    PresentationSettingsLayer Presentation;
    std::vector<GraphRecord>     Graphs;
    std::vector<ZoneHeader>       Zones;
    std::vector<TransitionRecord> Transitions;
    std::vector<DockDebugRecord> DockDebugMap;
    std::vector<LinkDebugRecord> LinkDebugMap;

    friend bool operator==(const WorldPartitionManifest&, const WorldPartitionManifest&) = default;
};

// Strict on identity and enums, tolerant on unknown keys (ignored, for forward
// compatibility). Returns nullopt with a message in *error on the first hard
// failure. Does not validate cross-references; that is WorldPartitionValidation.
[[nodiscard]] std::optional<WorldPartitionManifest>
ReadWorldPartitionManifest(const JsonValue& root, std::string* error);

// Writes every field, ids as hex strings, arrays in the order stored. Cooked-only
// fields are written only when nonzero/nonempty, so authored files stay clean.
[[nodiscard]] JsonValue WriteWorldPartitionManifest(const WorldPartitionManifest& manifest);

// What a zone or graph is called where people read it: its name, or its id when
// it has none. A name another of the world's zones (or graphs) shares carries
// the id after it, so each is told apart by what it shows; one the manifest
// lacks reads "missing" and its id.
[[nodiscard]] std::string ZoneDisplayName(const WorldPartitionManifest& manifest, ZoneId zone);
[[nodiscard]] std::string GraphDisplayName(const WorldPartitionManifest& manifest, GraphId graph);
// The zone (or graph) showing `name`, if one does.
[[nodiscard]] std::optional<ZoneId> ZoneDisplayedAs(const WorldPartitionManifest& manifest, std::string_view name);
[[nodiscard]] std::optional<GraphId> GraphDisplayedAs(const WorldPartitionManifest& manifest, std::string_view name);
[[nodiscard]] const ZoneHeader* FindZoneHeader(const WorldPartitionManifest& manifest, ZoneId zone);
[[nodiscard]] ZoneHeader* FindZoneHeader(WorldPartitionManifest& manifest, ZoneId zone);
// The innermost zone holding `point`: the smallest by volume where zones overlap.
[[nodiscard]] const ZoneHeader* InnermostZoneAt(const WorldPartitionManifest& manifest, Vec3d point,
                                                const std::function<bool(const ZoneHeader&)>& among = {});
