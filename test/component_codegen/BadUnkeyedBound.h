#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredValueTraits.h>

#include <string>

struct SENCHA_DATA_TYPE("test.codegen.bad", 1) BadUnkeyedBound
{
    SENCHA_FIELD("name")
    std::string Name;

    SENCHA_MIN(0)
    float Speed = 0.0f;
};
