#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredValueTraits.h>
#include <authored/VerbInvocation.h>
#include <authored/VerbResult.h>
#include <core/metadata/EnumSchema.h>
#include <ecs/EntityId.h>
#include <ecs/LeaseOwner.h>
#include <math/Vec.h>

#include <optional>

class BadThrow
{
public:
    SENCHA_VERB("test.bad.throw")
    VerbAdmission Throw(SENCHA_ARG("from") SENCHA_HELD_POINT std::optional<Vec2d> from);
};
