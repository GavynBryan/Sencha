#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredValueTraits.h>

#include <string>

struct SENCHA_RECORD SENCHA_DATA_TYPE("test.codegen.bad", 1) BadDataTypeRecord
{
    SENCHA_FIELD("name")
    std::string Name;
};
