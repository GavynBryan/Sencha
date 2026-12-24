#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/VerbInvocation.h>
#include <ecs/EntityId.h>

class BadLamp
{
public:
    SENCHA_VERB("test.bad.dim")
    SENCHA_UNITS("s")
    VerbAdmission Dim(SENCHA_TARGET("lamp") EntityId lamp);
};
