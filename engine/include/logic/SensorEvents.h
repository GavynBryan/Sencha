#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <ecs/EntityId.h>

// What a sensor volume tells its own responses about who crossed it.

struct SENCHA_EVENT("sensor.enter")
       SENCHA_EVENT_INSTIGATOR("activator")
       SENCHA_EVENT_ANSWERED_BY("sensor.occupants")
       SENCHA_LABEL("Enter")
       SENCHA_PHRASE("{source} is entered[ by {activator}]")
       SENCHA_CATEGORY("Sensor")
       SENCHA_DESCRIPTION("Something entered the volume.")
SensorEntered
{
    SENCHA_FIELD("activator")
    SENCHA_LABEL("Activator")
    SENCHA_TOOLTIP("The body or character the volume sensed.")
    EntityId Activator{};
};

struct SENCHA_EVENT("sensor.stay")
       SENCHA_EVENT_INSTIGATOR("activator")
       SENCHA_LABEL("Stay")
       SENCHA_PHRASE("{source} is occupied[ by {activator}]")
       SENCHA_CATEGORY("Sensor")
       SENCHA_DESCRIPTION("Something is inside the volume: every sample, its entry included.")
SensorStayed
{
    SENCHA_FIELD("activator")
    SENCHA_LABEL("Activator")
    SENCHA_TOOLTIP("The body or character the volume sensed.")
    EntityId Activator{};
};

struct SENCHA_EVENT("sensor.exit")
       SENCHA_EVENT_INSTIGATOR("activator")
       SENCHA_EVENT_ANSWERED_BY("sensor.occupants")
       SENCHA_LABEL("Exit")
       SENCHA_PHRASE("{source} is left[ by {activator}]")
       SENCHA_CATEGORY("Sensor")
       SENCHA_DESCRIPTION("Something left the volume.")
SensorExited
{
    SENCHA_FIELD("activator")
    SENCHA_LABEL("Activator")
    SENCHA_TOOLTIP("The body or character the volume sensed.")
    EntityId Activator{};
};

struct SENCHA_EVENT("sensor.interact")
       SENCHA_EVENT_INSTIGATOR("activator")
       SENCHA_LABEL("Interact")
       SENCHA_PHRASE("{source} is interacted with[ by {activator}]")
       SENCHA_CATEGORY("Sensor")
       SENCHA_DESCRIPTION("Something inside the volume asked to interact.")
SensorInteracted
{
    SENCHA_FIELD("activator")
    SENCHA_LABEL("Activator")
    SENCHA_TOOLTIP("The body or character the volume sensed.")
    EntityId Activator{};
};

#if !defined(SENCHA_CODEGEN)
#  include <logic/SensorEvents.sencha.h>
#endif
