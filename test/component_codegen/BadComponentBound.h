#pragma once

#include <authored/AuthoredAnnotations.h>
#include <ecs/ComponentAnnotations.h>

struct SENCHA_COMPONENT("test.codegen.bad_bounded") SENCHA_SCHEMA("BadBounded") BadComponentBound
{
    SENCHA_FIELD("speed")
    SENCHA_MIN(0)
    float Speed = 0.0f;
};
