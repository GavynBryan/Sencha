#pragma once

#include <authored/AuthoredApiDefinition.h>
#include <authored/AuthoredEventRegistry.h>
#include <authored/AuthoredValue.h>
#include <ecs/EntityId.h>

#include <string_view>

inline constexpr std::string_view kLinkCrossedEvent = "link.crossed";

// Delivered to both apertures of a link when a character passes through it.
struct LinkCrossed
{
    EntityId Instigator{};
};

template <>
struct AuthoredApiDefinition<LinkCrossed>
{
    static constexpr std::string_view EventName = kLinkCrossedEvent;
    static void Encode(const LinkCrossed& event, AuthoredArguments& payload)
    {
        payload.Resize(1);
        payload.Set(0, AuthoredValue::Entity(event.Instigator));
    }
};

void DeclareLinkCrossedEvent(AuthoredEventRegistrationScope& events);
