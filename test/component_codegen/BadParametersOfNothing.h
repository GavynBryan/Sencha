#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredParameters.h>

#include <string>
#include <vector>

struct SENCHA_RECORD BadParametersOfNothing
{
    SENCHA_FIELD("next")
    SENCHA_DATA_ASSET("test.codegen.bad")
    std::string Next;

    SENCHA_FIELD("settings")
    SENCHA_PARAMETERS_OF("missing")
    std::vector<AuthoredParameterValue> Settings{};
};
