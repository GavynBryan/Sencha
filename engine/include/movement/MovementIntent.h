#pragma once

#include <ecs/ComponentAnnotations.h>
#include <math/Vec.h>

#include <type_traits>

//=============================================================================
// MovementIntent
//
// One tick of move request for a character, written by a producer (player input
// mapping, an AI controller) and read by the locomotion operations. Separating
// the request from its resolution is what lets input, AI, and the mover vary
// independently. WishDir is planar in the character's gravity frame (the producer
// has already resolved any camera-relative framing), which is the world's for one
// that falls as the world does; IntentInWorld rotates it into world space. Its
// magnitude in [0, 1] carries input strength.
//
// This is the whole of what a character's own motion depends on for a tick, and
// that is deliberate: a client predicting its own movement replays these ticks
// from the records it kept, so anything that steers a body has to arrive here
// rather than through a queue or an entity that replay cannot re-create.
// Actions that ask the authority for something -- fire, cast, interact -- go the
// other way, through AbilityKit, where being answered late is correct.
//=============================================================================
struct SENCHA_COMPONENT("sencha.movement_intent") MovementIntent
{
    Vec3d WishDir = Vec3d::Zero();
    // The share of WishDir that points up instead of across, from -1, down, to 1: the
    // look's pitch, for a mode that climbs and dives. One that walks does not read it.
    float WishRise = 0.0f;
    // Held, not edge-triggered: a replayed tick has to see what the live tick
    // saw, and an edge is a fact about two ticks rather than one.
    bool Jump = false;
    // Held too. Only a character with a CharacterCrouch answers it.
    bool Crouch = false;
};

static_assert(std::is_trivially_copyable_v<MovementIntent>,
              "MovementIntent must be trivially copyable to live in ECS chunks");

#if !defined(SENCHA_CODEGEN)
#  include <movement/MovementIntent.sencha.h>
#endif
