#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredValueTraits.h>

#include <string>

struct SENCHA_DATA_TYPE("test.codegen.bad", 1) BadTwoReferences
{
    SENCHA_FIELD("target")
    SENCHA_ASSET(Scene)
    SENCHA_GAMEPLAY_TAG
    std::string Target;
};
