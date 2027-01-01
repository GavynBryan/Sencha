#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <ecs/EntityId.h>

#include <string>

// Delivered to the follower.
struct SENCHA_EVENT("spline.arrived")
       SENCHA_LABEL("Arrived at a stop")
       SENCHA_PHRASE("{source} arrives[ at {stop}]")
       SENCHA_CATEGORY("Splines")
       SENCHA_DESCRIPTION("This follower came to stand at a stop or at an end of its spline. One it passes by is no arrival.")
SplineArrived
{
    SENCHA_FIELD("stop")
    SENCHA_LABEL("Stop")
    SENCHA_TOOLTIP("The stop's name; empty at an end with no stop there.")
    std::string Stop;

    SENCHA_FIELD("spline")
    SENCHA_LABEL("Spline")
    EntityId Spline{};
};

#if !defined(SENCHA_CODEGEN)
#  include <spline/SplineArrivedEvent.sencha.h>
#endif
