#pragma once

#include <ecs/ComponentAnnotations.h>
#include <input/InputActionSource.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <type_traits>

// Presses of different actions one actor can have waiting; one more forgets the oldest.
inline constexpr std::size_t kAbilityPressBufferCapacity = 4;
// The longest a binding may listen back for a press: past this a late start reads as one nobody asked for.
inline constexpr std::uint16_t kAbilityBufferTicksMost = 60;

struct AbilityPress
{
    std::uint64_t Tick = 0;
    InputActionSourceId Source = kLocalInputActionSource;
    std::uint8_t Action = 0;
    // Its place among the edges of its tick.
    std::uint8_t Edge = 0;
    // The key came up again before anything answered.
    bool Released = false;
};

// The presses no ability could answer yet that a binding still listens for (docs/gameplay/abilitykit.md, "A press that
// waits"). This machine's own, on the actor from its first such press.
struct SENCHA_COMPONENT("sencha.ability_press_buffer") AbilityPressBuffer
{
    AbilityPress Entries[kAbilityPressBufferCapacity] = {};
    std::uint8_t Count = 0;

    [[nodiscard]] std::span<const AbilityPress> Waiting() const { return { Entries, Count }; }
    // The one press of an action that can wait; null for none.
    [[nodiscard]] AbilityPress* Find(std::uint8_t action);
    // The press it had to forget to make room, if any.
    std::optional<AbilityPress> Keep(const AbilityPress& press);
    void Forget(std::uint8_t action);
};

static_assert(std::is_trivially_copyable_v<AbilityPressBuffer>,
              "AbilityPressBuffer must be trivially copyable to live in ECS chunks");

#if !defined(SENCHA_CODEGEN)
#  include <abilities/AbilityPressBuffer.sencha.h>
#endif
