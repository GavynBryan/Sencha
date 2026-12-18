#pragma once

#include <authored/AuthoredApiDefinition.h>
#include <authored/AuthoredEventRegistry.h>
#include <authored/AuthoredValue.h>
#include <core/metadata/EnumSchema.h>
#include <ecs/EntityId.h>

#include <array>
#include <cstdint>
#include <string_view>

inline constexpr std::string_view kCarryEndedEvent = "carry.ended";

enum class CarryEnd : std::uint8_t
{
    TooFar,
    Parted,
    Gone,
};

template <>
struct EnumSchema<CarryEnd>
{
    static constexpr std::array Values = {
        EnumValue{ CarryEnd::TooFar, "too_far", "Too far", "Something kept the body from where it is held." },
        EnumValue{ CarryEnd::Parted, "parted", "Parted", "A portal, a teleport or a zone leaving took one from the other." },
        EnumValue{ CarryEnd::Gone, "gone", "Gone", "The carrier or the body was removed, or the carry cannot stand: it cannot be made, or the body is held twice or in a chain." },
    };
};

// Delivered to the body and to the carrier when a carry ends without `carry.drop`.
struct CarryEnded
{
    EntityId Carrier{};
    EntityId Body{};
    CarryEnd Reason = CarryEnd::TooFar;
};

template <>
struct AuthoredApiDefinition<CarryEnded>
{
    static constexpr std::string_view EventName = kCarryEndedEvent;
    static void Encode(const CarryEnded& event, AuthoredArguments& payload);
};

void DeclareCarryEndedEvent(AuthoredEventRegistrationScope& events);
