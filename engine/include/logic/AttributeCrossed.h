#pragma once

#include <authored/AuthoredApiDefinition.h>
#include <authored/AuthoredEventRegistry.h>
#include <authored/AuthoredValue.h>
#include <ecs/EntityId.h>
#include <effects/AttributeSettle.h>

#include <optional>
#include <span>
#include <string>
#include <string_view>

class AuthoredEventDispatcher;
class ResponsesSystem;
class World;
struct AuthoredEventDelivery;

inline constexpr std::string_view kAttributeCrossedEvent = "attribute.crossed";

// An attribute passed one of its declared thresholds, announced by the settle
// with the entity as its source (docs/gameplay/abilitykit.md, "Settling").
struct AttributeCrossed
{
    std::string Attribute;
    float Threshold = 0.0f;
    float Before = 0.0f;
    float After = 0.0f;
    // Fell to or below the threshold; otherwise rose above it.
    bool Fell = false;
    EntityId Instigator;
};

template <>
struct AuthoredApiDefinition<AttributeCrossed>
{
    static constexpr std::string_view EventName = kAttributeCrossedEvent;
    static void Encode(const AttributeCrossed& event, AuthoredArguments& payload)
    {
        payload.Resize(6);
        payload.Set(0, AuthoredValue::String(event.Attribute));
        payload.Set(1, AuthoredValue::Float(event.Threshold));
        payload.Set(2, AuthoredValue::Float(event.Before));
        payload.Set(3, AuthoredValue::Float(event.After));
        payload.Set(4, AuthoredValue::Enum(event.Fell ? "fell" : "rose"));
        payload.Set(5, AuthoredValue::Entity(event.Instigator));
    }
};

void DeclareAttributeCrossedEvent(AuthoredEventRegistrationScope& events);

// A delivered attribute.crossed, read back; none for any other payload.
[[nodiscard]] std::optional<AttributeCrossed> ReadAttributeCrossed(const AuthoredEventDelivery& delivery);

// Publishes each crossing for subscribers and offers it to its entity's own
// responses. One the queue refuses is offered again at the next settle.
void AnnounceAttributeCrossings(World& world, std::span<const AttributeCrossing> crossings,
                                AuthoredEventDispatcher& events, ResponsesSystem* responses);
