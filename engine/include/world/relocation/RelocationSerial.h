#pragma once

#include <ecs/ComponentAnnotations.h>
#include <ecs/EntityId.h>
#include <math/Quat.h>

#include <cstdint>
#include <type_traits>

class World;

// How finely LeanTurn is sent: as a pose's rotation is, which net/ decides and asserts.
inline constexpr float kLeanTurnRange = 1.0f;
inline constexpr std::uint8_t kLeanTurnBits = 12;

// Advanced by every relocation and every unmapped history snap
// (docs/gameplay/relocation.md). It may wrap. Predicted: an owner advances its
// own pawn's when it predicts a crossing.
struct SENCHA_COMPONENT("sencha.relocation_serial")
       SENCHA_SCHEMA("RelocationSerial")
       SENCHA_REPLICATED
       SENCHA_PREDICTED
RelocationSerial
{
    SENCHA_FIELD("value")
    std::uint32_t Value = 0;

    // How a tilted link carried a body it stood up, as a turn off standing in the body's own space;
    // the identity when any other move made Value.
    SENCHA_FIELD("lean_turn")
    SENCHA_QUANTIZE(-kLeanTurnRange, kLeanTurnRange, kLeanTurnBits)
    Quatf LeanTurn = Quatf::Identity();
};

static_assert(std::is_trivially_copyable_v<RelocationSerial>);

// The one way Value moves on, so a turn never stands beside a later serial.
constexpr void AdvanceRelocationSerial(RelocationSerial& serial, const Quatf& leanTurn = Quatf::Identity())
{
    serial = { .Value = serial.Value + 1, .LeanTurn = leanTurn };
}

// Zero for an entity never relocated.
[[nodiscard]] std::uint32_t RelocationSerialOf(const World& world, EntityId entity);

[[nodiscard]] constexpr bool SerialBefore(std::uint32_t a, std::uint32_t b)
{
    return static_cast<std::int32_t>(a - b) < 0;
}

#if !defined(SENCHA_CODEGEN)
#  include <world/relocation/RelocationSerial.sencha.h>
#endif
