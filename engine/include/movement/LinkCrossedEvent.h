#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <ecs/EntityId.h>

struct SENCHA_EVENT("link.crossed")
       SENCHA_EVENT_INSTIGATOR("instigator")
       SENCHA_LABEL("Crossed")
       SENCHA_PHRASE("{source} is passed through[ by {instigator}]")
       SENCHA_CATEGORY("Links")
       SENCHA_DESCRIPTION("Someone passed through this link. Heard at both of its apertures, and once by what listens "
                          "anywhere.")
LinkCrossed
{
    SENCHA_FIELD("instigator")
    SENCHA_LABEL("Instigator")
    SENCHA_TOOLTIP("Who passed through.")
    EntityId Instigator{};
};

#if !defined(SENCHA_CODEGEN)
#  include <movement/LinkCrossedEvent.sencha.h>
#endif
