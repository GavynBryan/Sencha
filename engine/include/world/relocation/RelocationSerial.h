#pragma once

#include <ecs/ComponentAnnotations.h>
#include <ecs/EntityId.h>

#include <cstdint>
#include <type_traits>

class World;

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
};

static_assert(std::is_trivially_copyable_v<RelocationSerial>);

// Zero for an entity never relocated.
[[nodiscard]] std::uint32_t RelocationSerialOf(const World& world, EntityId entity);

[[nodiscard]] constexpr bool SerialBefore(std::uint32_t a, std::uint32_t b)
{
    return static_cast<std::int32_t>(a - b) < 0;
}

#if !defined(SENCHA_CODEGEN)
#  include <world/relocation/RelocationSerial.sencha.h>
#endif
