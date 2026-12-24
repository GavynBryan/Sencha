#pragma once

#include <core/metadata/ScalarGroup.h>
#include <ecs/ComponentAnnotations.h>
#include <ecs/EntityId.h>
#include <math/Quat.h>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <type_traits>

// docs/gameplay/relocation.md, "RelocationTurns".
inline constexpr std::size_t kRelocationTurnDepth = 8;

struct RelocationTurnSerials
{
    std::uint32_t Values[kRelocationTurnDepth] = {};

    friend bool operator==(const RelocationTurnSerials&, const RelocationTurnSerials&) = default;
};

struct RelocationTurnRotations
{
    Quatf Values[kRelocationTurnDepth] = {};

    friend bool operator==(const RelocationTurnRotations&, const RelocationTurnRotations&) = default;
};

template <>
struct PackedScalarGroup<RelocationTurnSerials>
{
    static constexpr std::size_t Count = kRelocationTurnDepth;
    using Component = std::uint32_t;
};

template <>
struct PackedScalarGroup<RelocationTurnRotations>
{
    static constexpr std::size_t Count = kRelocationTurnDepth * 4;
    using Component = float;
};

// Each recent relocation's rotations, old space to new, by serial, oldest first.
struct SENCHA_COMPONENT("sencha.relocation_turns")
       SENCHA_SCHEMA("RelocationTurns")
       SENCHA_REPLICATED
       SENCHA_PREDICTED
RelocationTurns
{
    SENCHA_FIELD("serials")
    SENCHA_OWNER_ONLY
    RelocationTurnSerials Serials;

    // The link's own rotations, which the camera's righting reads.
    SENCHA_FIELD("rotations")
    SENCHA_OWNER_ONLY
    RelocationTurnRotations Rotations;

    // What turned the aim, in the entity's own gravity frame, which commands, replay and the orbit camera read.
    SENCHA_FIELD("aim_rotations")
    SENCHA_OWNER_ONLY
    RelocationTurnRotations AimTurnsInFrame;

    // Every serial after this one is accounted for: listed, or a move that turned nothing.
    SENCHA_FIELD("floor")
    SENCHA_OWNER_ONLY
    std::uint32_t Floor = 0;

    SENCHA_FIELD("count")
    SENCHA_OWNER_ONLY
    std::uint32_t Count = 0;

    // Bit `n` is entry `n`'s RelocationTurnRecord::NeedsRighting.
    SENCHA_FIELD("needs_righting")
    SENCHA_OWNER_ONLY
    std::uint32_t NeedsRightingBits = 0;
};

static_assert(kRelocationTurnDepth <= std::numeric_limits<std::uint32_t>::digits, "each entry has a bit of its own");

static_assert(std::is_trivially_copyable_v<RelocationTurns>);

class World;

void StartRelocationTurns(World& world, EntityId entity);

struct RelocationTurnRecord
{
    Quatf Rotation = Quatf::Identity();
    // What turned an aim: Rotation, or less of its tilt, in the entity's own gravity frame.
    Quatf AimTurnInFrame = Quatf::Identity();
    // NeedsRighting (math/geometry/3d/RigidMapping.h) of the body it carried.
    bool NeedsRighting = false;
};

void RecordRelocationTurn(RelocationTurns& turns, std::uint32_t serial, const RelocationTurnRecord& turn);

// A serial counts an entity's relocations. What turned an aim in those in (from, to]: it takes one as it
// stood at serial `from` to what it is at `to`. Nothing when `from` is after `to` or older than the turns kept.
[[nodiscard]] std::optional<Quatf> AimTurnBetween(const RelocationTurns& turns, std::uint32_t from, std::uint32_t to);

// The relocation that advanced the entity to `serial`, its rotation the identity for a link that only
// moves. Nothing for a serial a placement made, or one older than the turns kept.
[[nodiscard]] std::optional<RelocationTurnRecord> TurnRecordAt(const RelocationTurns& turns, std::uint32_t serial);

#if !defined(SENCHA_CODEGEN)
#  include <world/relocation/RelocationTurns.sencha.h>
#endif
