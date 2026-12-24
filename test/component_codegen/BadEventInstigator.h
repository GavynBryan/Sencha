#pragma once

#include <authored/AuthoredAnnotations.h>
#include <ecs/EntityId.h>

// Refused: who is responsible is an entity, and this field is a number.
struct SENCHA_EVENT("test.bad.instigator") SENCHA_EVENT_INSTIGATOR("amount") BadInstigatorEvent
{
    SENCHA_FIELD("instigator")
    EntityId Instigator{};

    SENCHA_FIELD("amount")
    int Amount = 0;
};
