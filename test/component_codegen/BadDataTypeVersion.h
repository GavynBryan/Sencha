#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredValueTraits.h>

#include <string>

struct SENCHA_DATA_TYPE("test.codegen.bad", 0) BadDataTypeVersion
{
    SENCHA_FIELD("name")
    std::string Name;
};
