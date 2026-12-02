#pragma once

#include <core/assets/AssetId.h>
#include <core/identity/Id.h>
#include <core/json/JsonValue.h>
#include <math/geometry/3d/Transform3d.h>
#include <physics/SensorOverlaps.h>
#include <zone/WorldPartitionIds.h>
#include <zone/ZoneId.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// One zone's named lists, exactly as a save file holds them: docs/gameplay/saves.md, "Levels".

// Self-contained, immutable, shared between the zone store, a save being written and a save just read.
using EncodedZoneLists = std::shared_ptr<const std::vector<std::byte>>;

struct ZoneStateList
{
    std::string Name;
    std::uint32_t Version = 1;
    std::vector<std::byte> Payload;

    friend bool operator==(const ZoneStateList&, const ZoneStateList&) = default;
};

inline constexpr std::string_view kDestroyedZoneList = "destroyed";
inline constexpr std::string_view kChangedZoneList = "changed";
inline constexpr std::string_view kHeldZoneList = "held";
inline constexpr std::string_view kGainedZoneList = "gained";
inline constexpr std::string_view kOccupiedZoneList = "occupied";
inline constexpr std::string_view kMovedZoneList = "moved";
inline constexpr std::string_view kHuntingZoneList = "hunting";
// The newest version of each known list this build reads, and the one it writes.
inline constexpr std::uint32_t kZoneListVersion = 1;

[[nodiscard]] bool IsKnownZoneList(std::string_view name);

[[nodiscard]] EncodedZoneLists EncodeZoneLists(std::span<const ZoneStateList> lists);
[[nodiscard]] std::optional<std::vector<ZoneStateList>> DecodeZoneLists(std::span<const std::byte> bytes);

[[nodiscard]] std::vector<std::byte> EncodeIdList(std::span<const PersistentEntityId> ids);
[[nodiscard]] std::optional<std::vector<PersistentEntityId>> DecodeIdList(std::span<const std::byte> payload);

struct ZoneListEntity
{
    PersistentEntityId Id;
    JsonValue Value;
};

// `changed`: each entity's patch. `held`: each record's components.
[[nodiscard]] std::vector<std::byte> EncodeEntityList(std::span<const ZoneListEntity> entities);
[[nodiscard]] std::optional<std::vector<ZoneListEntity>> DecodeEntityList(std::span<const std::byte> payload);

// `occupied`: each sensor of the zone and what was inside it.
[[nodiscard]] std::vector<std::byte> EncodeOccupiedList(std::span<const SensorSeed> pairs);
[[nodiscard]] std::optional<std::vector<SensorSeed>> DecodeOccupiedList(std::span<const std::byte> payload);

// `moved`: each authored entity of the zone that another zone holds, and that zone.
struct MovedZonePointer
{
    PersistentEntityId Id;
    ZoneId Holder;

    friend bool operator==(const MovedZonePointer&, const MovedZonePointer&) = default;
};

[[nodiscard]] std::vector<std::byte> EncodeMovedList(std::span<const MovedZonePointer> pointers);
[[nodiscard]] std::optional<std::vector<MovedZonePointer>> DecodeMovedList(std::span<const std::byte> payload);

// `hunting`: each hunter of the zone still on its way to its quarry, and the dock it is heading for.
struct HuntingZoneEntry
{
    PersistentEntityId Id;
    // Invalid until a dock is chosen.
    DockId Next;
    float SecondsLeft = 0.0f;
    // Metres a second.
    float Speed = 0.0f;
    // Metres its root stands above its feet, so it arrives standing on a floor.
    float Lift = 0.0f;
    // The navigation profile it lands on, by gameplay tag name; empty for none.
    std::string Profile;
    // Whom it hunts, found again by this identity wherever that one is now.
    PersistentEntityId Quarry;
    // Where its root stood when it started or last went through a dock, so travel times read no record.
    Vec3d Position = Vec3d::Zero();
    // It replicated when it left, which nothing it is made again from says.
    bool Replicated = false;

    friend bool operator==(const HuntingZoneEntry&, const HuntingZoneEntry&) = default;
};

[[nodiscard]] std::vector<std::byte> EncodeHuntingList(std::span<const HuntingZoneEntry> entries);
[[nodiscard]] std::optional<std::vector<HuntingZoneEntry>> DecodeHuntingList(std::span<const std::byte> payload);

struct GainedZoneMember
{
    std::string Form;
    std::vector<std::byte> Payload;

    friend bool operator==(const GainedZoneMember&, const GainedZoneMember&) = default;
};

[[nodiscard]] std::vector<std::byte> EncodeGainedList(std::span<const GainedZoneMember> members);
[[nodiscard]] std::optional<std::vector<GainedZoneMember>> DecodeGainedList(std::span<const std::byte> payload);

// Each form's payload is the member's persistent id, then JSON text: its entity record for `whole`; its
// source, root transform and patch against the source's root for `from_source`; for `moved`, an authored
// entity another zone made, that zone, its parent's id, its place in its parent's frame, its record and
// whether it replicated.
inline constexpr std::string_view kWholeGainedForm = "whole";
inline constexpr std::string_view kSourceGainedForm = "from_source";
inline constexpr std::string_view kMovedGainedForm = "moved";

[[nodiscard]] bool IsMadeGainedForm(std::string_view form);

[[nodiscard]] std::vector<std::byte> EncodeGainedMember(const ZoneListEntity& entity);
[[nodiscard]] std::optional<ZoneListEntity> DecodeGainedMember(std::span<const std::byte> payload);
[[nodiscard]] std::optional<PersistentEntityId> GainedMemberId(std::span<const std::byte> payload);

// A `from_source` member's parts.
struct SourceGainedMember
{
    PersistentEntityId Id;
    AssetId Source;
    Transform3f Root = Transform3f::Identity();
    // Against the source's root; an object.
    JsonValue Patch;
};

[[nodiscard]] GainedZoneMember EncodeSourceGainedMember(const SourceGainedMember& member);
[[nodiscard]] std::optional<SourceGainedMember> DecodeSourceGainedMember(std::span<const std::byte> payload);

// A `moved` member's parts (docs/gameplay/saves.md, "What moved").
struct MovedGainedMember
{
    PersistentEntityId Id;
    // The zone that authored it; absent for a kept run-time child, and in an
    // authority's account of one carried into the persistent partition.
    std::optional<ZoneId> Origin;
    std::optional<PersistentEntityId> Parent;
    // In its parent's frame.
    Transform3f Place = Transform3f::Identity();
    // Its entity record, without LocalTransform; an object.
    JsonValue Record;
    // It replicated when it was written, which its record cannot say: replication is marked at run time.
    bool Replicated = false;
};

[[nodiscard]] GainedZoneMember EncodeMovedGainedMember(const MovedGainedMember& member);
[[nodiscard]] std::optional<MovedGainedMember> DecodeMovedGainedMember(std::span<const std::byte> payload);

// A member's place whatever its form, and the member with it changed: a
// `whole` member keeps it in its record under `wholeTransformKey`, LocalTransform's
// serializer key. Nullopt for a form with no place or a payload that does not read.
[[nodiscard]] std::optional<Transform3f> GainedMemberPlace(const GainedZoneMember& member,
                                                           std::string_view wholeTransformKey);
[[nodiscard]] std::optional<GainedZoneMember> WithGainedMemberPlace(const GainedZoneMember& member,
                                                                    const Transform3f& place,
                                                                    std::string_view wholeTransformKey);
