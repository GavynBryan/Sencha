#pragma once

#include <components/StrideCycle.h>
#include <ecs/ComponentAnnotations.h>
#include <ecs/ComponentTraits.h>
#include <gameplay_tags/GameplayTagId.h>
#include <math/Vec.h>

#include <tuple>
#include <type_traits>

// A character whose steps, jumps and landings are noted, and the cues they are presented with
// (docs/gameplay/movement.md, "Footfalls"). Its steps are counted by its StrideCycle.
struct SENCHA_COMPONENT("sencha.footfalls")
       SENCHA_SCHEMA("Footfalls")
       SENCHA_SCENE_CHUNK("FTFL")
Footfalls
{
    SENCHA_FIELD("step_cue")
    SENCHA_OPTIONAL
    SENCHA_TOOLTIP("A cue presented at each step. Needs a stride length in the movement profile.")
    GameplayTagId StepCue{};

    SENCHA_FIELD("full_step_speed")
    SENCHA_OPTIONAL
    SENCHA_TOOLTIP("Metres per second across the ground at which a step's strength is 1. Slower steps are weaker.")
    float FullStepSpeed = 6.0f;

    SENCHA_FIELD("land_cue")
    SENCHA_OPTIONAL
    SENCHA_TOOLTIP("A cue presented where it lands.")
    GameplayTagId LandCue{};

    SENCHA_FIELD("least_land_speed")
    SENCHA_OPTIONAL
    SENCHA_TOOLTIP("Metres per second into the ground below which coming down is no landing. Nor is coming down after less than a tenth of a second off the ground.")
    float LeastLandSpeed = 2.0f;

    SENCHA_FIELD("full_land_speed")
    SENCHA_OPTIONAL
    SENCHA_TOOLTIP("Metres per second into the ground at which a landing's strength is 1.")
    float FullLandSpeed = 12.0f;

    SENCHA_FIELD("hard_land_cue")
    SENCHA_OPTIONAL
    SENCHA_TOOLTIP("A cue presented in place of the landing's when it is a hard one.")
    GameplayTagId HardLandCue{};

    SENCHA_FIELD("hard_land_speed")
    SENCHA_OPTIONAL
    SENCHA_TOOLTIP("Metres per second into the ground from which a landing is hard.")
    float HardLandSpeed = 8.0f;

    SENCHA_FIELD("jump_cue")
    SENCHA_OPTIONAL
    SENCHA_TOOLTIP("A cue presented where it jumps from.")
    GameplayTagId JumpCue{};
};

static_assert(std::is_trivially_copyable_v<Footfalls>);

// Kept by FootfallSystem.
struct SENCHA_COMPONENT("sencha.footfall_state") FootfallState
{
    float SecondsOffGround = 0.0f; // in the character's own time
    // Whether it jumped in the tick last begun, however many steps that tick took.
    bool Jumped = false;
    // What it last stood on, once it has stood.
    bool Stood = false;
    Vec3d Point = Vec3d::Zero();
    Vec3d Normal = Vec3d::Up();
    GameplayTagId SurfaceKind{};
};

#if !defined(SENCHA_CODEGEN)
#  include <movement/components/Footfalls.sencha.h>
#endif

template <>
struct ComponentTraits<Footfalls>
{
    using DerivedComponents = std::tuple<StrideCycle, FootfallState>;
};
