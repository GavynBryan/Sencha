#pragma once

#include <ecs/ComponentAnnotations.h>
#include <ecs/EntityId.h>

#include <type_traits>

// On a body this machine draws from inside: the entity drawn in its place, such as
// a view model. Its rig answers first for the body's sockets and for the intents
// anim.present plays; the body answers for what it lacks, and for all of it once it
// has ended. Runtime only: never saved or sent. Operations: presentation/BodyStandInOf.h.
struct SENCHA_COMPONENT("sencha.body_stand_in") BodyStandIn
{
    EntityId Entity;
};

static_assert(std::is_trivially_copyable_v<BodyStandIn>,
              "BodyStandIn must be trivially copyable to live in ECS chunks");

#if !defined(SENCHA_CODEGEN)
#  include <presentation/BodyStandIn.sencha.h>
#endif
