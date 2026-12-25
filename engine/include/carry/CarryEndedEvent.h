#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <core/metadata/EnumSchema.h>
#include <ecs/EntityId.h>

#include <array>
#include <cstdint>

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
struct SENCHA_EVENT("carry.ended")
       SENCHA_EVENT_ANSWERED_BY("carry.carrying")
       SENCHA_LABEL("Carry ended")
       SENCHA_PHRASE("{source} is let go without being dropped[: {reason}]")
       SENCHA_CATEGORY("Physics")
       SENCHA_DESCRIPTION("This was carried, or was carrying, and the body was let go without being dropped.")
CarryEnded
{
    SENCHA_FIELD("carrier")
    SENCHA_LABEL("Carrier")
    SENCHA_TOOLTIP("Who carried it; none when they are gone.")
    EntityId Carrier{};

    SENCHA_FIELD("body")
    SENCHA_LABEL("Body")
    SENCHA_TOOLTIP("What was carried; none when it is gone.")
    EntityId Body{};

    SENCHA_FIELD("reason")
    SENCHA_LABEL("Reason")
    SENCHA_TOOLTIP("Why it ended.")
    CarryEnd Reason = CarryEnd::TooFar;
};

#if !defined(SENCHA_CODEGEN)
#  include <carry/CarryEndedEvent.sencha.h>
#endif
