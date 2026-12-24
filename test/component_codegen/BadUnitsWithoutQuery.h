#pragma once

#include <authored/AuthoredAnnotations.h>
#include <ecs/ComponentAnnotations.h>

struct SENCHA_COMPONENT("test.codegen.bad_units") SENCHA_SCHEMA("BadUnits") BadUnitsWithoutQuery
{
    SENCHA_FIELD("held")
    SENCHA_UNITS("s")
    float Held = 0.0f;
};
