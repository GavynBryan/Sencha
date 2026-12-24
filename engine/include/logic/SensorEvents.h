#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <ecs/EntityId.h>

#include <string_view>

// What a sensor volume tells its own responses about who crossed it.

struct SENCHA_EVENT("sensor.enter")
       SENCHA_EVENT_INSTIGATOR("activator")
       SENCHA_LABEL("Enter")
       SENCHA_CATEGORY("Sensor")
       SENCHA_DESCRIPTION("Something entered the volume.")
SensorEntered
{
    SENCHA_FIELD("activator")
    SENCHA_LABEL("Activator")
    SENCHA_DESCRIPTION("The body or character the volume sensed.")
    EntityId Activator{};
};

struct SENCHA_EVENT("sensor.stay")
       SENCHA_EVENT_INSTIGATOR("activator")
       SENCHA_LABEL("Stay")
       SENCHA_CATEGORY("Sensor")
       SENCHA_DESCRIPTION("Something is inside the volume: every sample, its entry included.")
SensorStayed
{
    SENCHA_FIELD("activator")
    SENCHA_LABEL("Activator")
    SENCHA_DESCRIPTION("The body or character the volume sensed.")
    EntityId Activator{};
};

struct SENCHA_EVENT("sensor.exit")
       SENCHA_EVENT_INSTIGATOR("activator")
       SENCHA_LABEL("Exit")
       SENCHA_CATEGORY("Sensor")
       SENCHA_DESCRIPTION("Something left the volume.")
SensorExited
{
    SENCHA_FIELD("activator")
    SENCHA_LABEL("Activator")
    SENCHA_DESCRIPTION("The body or character the volume sensed.")
    EntityId Activator{};
};

struct SENCHA_EVENT("sensor.interact")
       SENCHA_EVENT_INSTIGATOR("activator")
       SENCHA_LABEL("Interact")
       SENCHA_CATEGORY("Sensor")
       SENCHA_DESCRIPTION("Something inside the volume asked to interact.")
SensorInteracted
{
    SENCHA_FIELD("activator")
    SENCHA_LABEL("Activator")
    SENCHA_DESCRIPTION("The body or character the volume sensed.")
    EntityId Activator{};
};

#if !defined(SENCHA_CODEGEN)
#  include <logic/SensorEvents.sencha.h>

inline constexpr std::string_view kSensorEnterEvent = AuthoredApiDefinition<SensorEntered>::EventName;
inline constexpr std::string_view kSensorStayEvent = AuthoredApiDefinition<SensorStayed>::EventName;
inline constexpr std::string_view kSensorExitEvent = AuthoredApiDefinition<SensorExited>::EventName;
inline constexpr std::string_view kSensorInteractEvent = AuthoredApiDefinition<SensorInteracted>::EventName;
#endif
