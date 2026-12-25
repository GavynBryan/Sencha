#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <core/metadata/EnumSchema.h>
#include <ecs/EntityId.h>
#include <effects/AttributeSettle.h>

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

class AuthoredEventDispatcher;
class World;
struct AuthoredEventDelivery;

enum class ThresholdDirection : std::uint8_t
{
    Fell,
    Rose,
};

template <>
struct EnumSchema<ThresholdDirection>
{
    static constexpr std::array Values = {
        EnumValue{ ThresholdDirection::Fell, "fell", "Fell", "To the threshold or below it." },
        EnumValue{ ThresholdDirection::Rose, "rose", "Rose", "Above the threshold." },
    };
};

// Announced by the settle with the entity as its source (docs/gameplay/abilitykit.md, "Settling").
struct SENCHA_EVENT("attribute.crossed")
       SENCHA_EVENT_INSTIGATOR("instigator")
       SENCHA_EVENT_ANSWERED_BY("attribute.fraction")
       SENCHA_LABEL("Attribute crossed")
       SENCHA_PHRASE("{source}'s attributes cross a threshold[: {attribute}][ at {threshold}][, {direction}]")
       SENCHA_CATEGORY("Attributes")
       SENCHA_DESCRIPTION("One of this entity's attributes passed a threshold its declaration names.")
AttributeCrossed
{
    SENCHA_FIELD("attribute")
    SENCHA_LABEL("Attribute")
    SENCHA_TOOLTIP("The attribute's name, e.g. Health.")
    std::string Attribute;

    SENCHA_FIELD("threshold")
    SENCHA_LABEL("Threshold")
    float Threshold = 0.0f;

    SENCHA_FIELD("before")
    SENCHA_LABEL("Before")
    SENCHA_TOOLTIP("What it last settled at.")
    float Before = 0.0f;

    SENCHA_FIELD("after")
    SENCHA_LABEL("After")
    float After = 0.0f;

    SENCHA_FIELD("direction")
    SENCHA_LABEL("Direction")
    ThresholdDirection Direction = ThresholdDirection::Fell;

    SENCHA_FIELD("instigator")
    SENCHA_LABEL("Instigator")
    SENCHA_TOOLTIP("Who applied the effect that moved it this way; none when no effect did.")
    EntityId Instigator;
};

// A delivered attribute.crossed, read back; none for any other payload.
[[nodiscard]] std::optional<AttributeCrossed> ReadAttributeCrossed(const AuthoredEventDelivery& delivery);

// Announces each crossing at its entity. One the queue refuses is offered again
// at the next settle.
void AnnounceAttributeCrossings(World& world, std::span<const AttributeCrossing> crossings,
                                AuthoredEventDispatcher& events);

#if !defined(SENCHA_CODEGEN)
#  include <logic/AttributeCrossed.sencha.h>
#endif
