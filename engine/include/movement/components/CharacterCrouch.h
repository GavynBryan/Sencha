#pragma once

#include <ecs/ComponentAnnotations.h>

#include <type_traits>

//=============================================================================
// CharacterCrouch
//
// A character that can make itself shorter while its MovementIntent asks, its
// feet staying where they stand. It says how tall the character is:
// CharacterController::Height follows it, and its AimOrigin goes down with the
// top of the body. Opt-in; StepCrouch is its only writer. See
// docs/gameplay/movement.md, "Crouching".
//=============================================================================
struct SENCHA_COMPONENT("sencha.character_crouch")
       SENCHA_SCHEMA("CharacterCrouch")
       SENCHA_SCENE_CHUNK("CCRH")
       SENCHA_REPLICATED
       SENCHA_PREDICTED
       SENCHA_SAVED
CharacterCrouch
{
    SENCHA_FIELD("standing_height")
    SENCHA_LOCAL_ONLY
    SENCHA_TOOLTIP("How tall the body is when it stands. Takes the place of the Character Controller's height.")
    float StandingHeight = 1.8f;

    SENCHA_FIELD("crouched_height")
    SENCHA_LOCAL_ONLY
    SENCHA_TOOLTIP("How tall it is when fully crouched, and never less than twice its radius.")
    float CrouchedHeight = 1.2f;

    SENCHA_FIELD("seconds")
    SENCHA_LOCAL_ONLY
    SENCHA_TOOLTIP("How long it takes to go all the way down, and up again.")
    float Seconds = 0.15f;

    SENCHA_FIELD("eye_below_top")
    SENCHA_LOCAL_ONLY
    SENCHA_LABEL("Eye below top")
    SENCHA_TOOLTIP("How far below the top of the body it aims from, standing or crouched.")
    float EyeBelowTop = 0.2f;

    // Metres shorter than it stands.
    SENCHA_FIELD("lowered")
    SENCHA_RUNTIME
    float Lowered = 0.0f;

    // As the step before left it, for drawing between the two.
    SENCHA_FIELD("lowered_before")
    SENCHA_OWNER_ONLY
    SENCHA_RUNTIME
    float LoweredBefore = 0.0f;
};

static_assert(std::is_trivially_copyable_v<CharacterCrouch>);

#if !defined(SENCHA_CODEGEN)
#  include <movement/components/CharacterCrouch.sencha.h>
#endif
