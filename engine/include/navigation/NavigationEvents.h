#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <ecs/EntityId.h>
#include <navigation/NavAgent.h>

// Announced at the agent when the order it has ends by itself. One that is stopped or replaced announces nothing,
// nor does one that follows, which stays with its subject until then or until it fails.

struct SENCHA_EVENT("navigation.arrived")
       SENCHA_EVENT_SOURCE(NavAgent)
       SENCHA_EVENT_ANSWERED_BY("navigation.phase")
       SENCHA_LABEL("Arrived")
       SENCHA_PHRASE("{source} arrives[ at {subject}]")
       SENCHA_CATEGORY("Navigation")
       SENCHA_DESCRIPTION("This agent reached where it was sent.")
NavigationArrived
{
    SENCHA_FIELD("subject")
    SENCHA_LABEL("Subject")
    SENCHA_TOOLTIP("What it was sent to; none for a point.")
    EntityId Subject{};
};

struct SENCHA_EVENT("navigation.failed")
       SENCHA_EVENT_SOURCE(NavAgent)
       SENCHA_EVENT_ANSWERED_BY("navigation.failure")
       SENCHA_LABEL("Failed to arrive")
       SENCHA_PHRASE("{source} cannot arrive[ at {subject}][: {reason}]")
       SENCHA_CATEGORY("Navigation")
       SENCHA_DESCRIPTION("This agent cannot reach where it was sent, and has given up.")
NavigationFailed
{
    SENCHA_FIELD("reason")
    SENCHA_LABEL("Reason")
    NavAgentFailure Reason = NavAgentFailure::None;

    SENCHA_FIELD("subject")
    SENCHA_LABEL("Subject")
    SENCHA_TOOLTIP("What it was sent to; none for a point. It may be gone.")
    EntityId Subject{};
};

#if !defined(SENCHA_CODEGEN)
#  include <navigation/NavigationEvents.sencha.h>
#endif
