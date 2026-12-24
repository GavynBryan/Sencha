#pragma once

#include <authored/AuthoredAnnotations.h>
#include <ecs/EntityId.h>
#include <math/Vec.h>

// A place, the way it faces, and who stands there: what a place evaluation's slot
// holds, and how a query answers with one. A point with an entity takes its position
// and forward from the entity's WorldTransform at run time; the two here are then ignored.
struct SENCHA_RECORD CandidatePoint
{
    SENCHA_FIELD("position") SENCHA_LABEL("Position")
    Vec3d Position = Vec3d::Zero();

    SENCHA_FIELD("forward") SENCHA_LABEL("Forward")
    Vec3d Forward = Vec3d::Zero();

    SENCHA_FIELD("entity") SENCHA_LABEL("Entity")
    EntityId Entity{};
};

#if !defined(SENCHA_CODEGEN)
#  include <spatial/candidates/CandidatePoint.sencha.h>
#endif
