#pragma once

#include <core/metadata/ScalarGroup.h>
#include <ecs/ComponentAnnotations.h>
#include <ecs/EntityId.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <type_traits>

// docs/gameplay/relocation.md, "RelocationTurns".
inline constexpr std::size_t kRelocationTurnDepth = 8;

struct RelocationTurnSerials
{
    std::uint32_t Values[kRelocationTurnDepth] = {};

    friend bool operator==(const RelocationTurnSerials&, const RelocationTurnSerials&) = default;
};

// Radians about world up.
struct RelocationTurnYaws
{
    float Values[kRelocationTurnDepth] = {};

    friend bool operator==(const RelocationTurnYaws&, const RelocationTurnYaws&) = default;
};

template <>
struct PackedScalarGroup<RelocationTurnSerials>
{
    static constexpr std::size_t Count = kRelocationTurnDepth;
    using Component = std::uint32_t;
};

template <>
struct PackedScalarGroup<RelocationTurnYaws>
{
    static constexpr std::size_t Count = kRelocationTurnDepth;
    using Component = float;
};

// The turn about world up of an entity's latest relocations, by the serial each
// advanced to, oldest first.
struct SENCHA_COMPONENT("sencha.relocation_turns")
       SENCHA_SCHEMA("RelocationTurns")
       SENCHA_REPLICATED
       SENCHA_PREDICTED
RelocationTurns
{
    SENCHA_FIELD("serials")
    SENCHA_OWNER_ONLY
    RelocationTurnSerials Serials;

    SENCHA_FIELD("yaws")
    SENCHA_OWNER_ONLY
    RelocationTurnYaws Yaws;

    // Every serial after this one is accounted for: listed, or a move that turned nothing.
    SENCHA_FIELD("floor")
    SENCHA_OWNER_ONLY
    std::uint32_t Floor = 0;

    SENCHA_FIELD("count")
    SENCHA_OWNER_ONLY
    std::uint32_t Count = 0;
};

static_assert(std::is_trivially_copyable_v<RelocationTurns>);

class World;

// Begins an entity's turns at its current serial, so a relocation from before
// it carried them is never counted as one that turned nothing.
void StartRelocationTurns(World& world, EntityId entity);

void RecordRelocationTurn(RelocationTurns& turns, std::uint32_t serial, float yaw);

// Radians about world up from serial `from` to serial `to`. Nothing when `from`
// is after `to`, or older than the turns kept.
[[nodiscard]] std::optional<float> TurnBetween(const RelocationTurns& turns, std::uint32_t from, std::uint32_t to);

// Serials wrap; this orders two within half the range of each other.
[[nodiscard]] constexpr bool SerialBefore(std::uint32_t a, std::uint32_t b)
{
    return static_cast<std::int32_t>(a - b) < 0;
}

#if !defined(SENCHA_CODEGEN)
#  include <world/relocation/RelocationTurns.sencha.h>
#endif
