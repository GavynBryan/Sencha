#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <authored/AuthoredValueDesc.h>
#include <ecs/EntityId.h>
#include <gameplay_tags/GameplayTagId.h>

#include <string_view>

// One graph signalling another is an event at the other's entity, heard as any event is.
struct SENCHA_EVENT("logic.signalled")
       SENCHA_EVENT_INSTIGATOR("instigator")
       SENCHA_LABEL("Graph signalled")
       SENCHA_PHRASE("{source} is signalled[ {signal}]")
       SENCHA_CATEGORY("Logic")
       SENCHA_DESCRIPTION("A graph or a response signalled the graph on this entity.")
LogicSignalled
{
    SENCHA_FIELD("signal")
    SENCHA_LABEL("Signal")
    SENCHA_TOOLTIP("Which of the things it may be signalled to do.")
    GameplayTagId Signal{};

    SENCHA_FIELD("instigator")
    SENCHA_LABEL("Instigator")
    SENCHA_TOOLTIP("Whoever is responsible, when anyone is.")
    EntityId Instigator{};
};

inline constexpr std::string_view kLogicSignalEvent = "logic.signalled";

// The gameplay tag under `member`, as the event's `signal` field.
bool ReadLogicSignalName(const JsonValue& authored, std::string_view member, std::string_view where,
                         AuthoredArgumentDesc& out, const AuthoredDescReading& reading);

#if !defined(SENCHA_CODEGEN)
#  include <logic/steps/LogicSignal.sencha.h>
#endif
