#pragma once

#include <authored/AuthoredApiDefinition.h>
#include <authored/AuthoredEventRegistry.h>
#include <authored/AuthoredValue.h>
#include <ecs/EntityId.h>

#include <string_view>

inline constexpr std::string_view kJointBrokenEvent = "joint.broken";

// Delivered to a joint when it breaks.
struct JointBroken
{
    EntityId A{};
    EntityId B{};
};

template <>
struct AuthoredApiDefinition<JointBroken>
{
    static constexpr std::string_view EventName = kJointBrokenEvent;
    static void Encode(const JointBroken& event, AuthoredArguments& payload)
    {
        payload.Resize(2);
        payload.Set(0, AuthoredValue::Entity(event.A));
        payload.Set(1, AuthoredValue::Entity(event.B));
    }
};

void DeclareJointBrokenEvent(AuthoredEventRegistrationScope& events);
