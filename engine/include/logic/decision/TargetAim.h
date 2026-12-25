#pragma once

#include <controller/LookOrientation.h>
#include <core/text/InlineString.h>
#include <ecs/ComponentAnnotations.h>
#include <ecs/ComponentTraits.h>
#include <gameplay_tags/GameplayTagId.h>
#include <logic/decision/DecisionAgent.h>
#include <perception/ObservationMemory.h>

#include <tuple>
#include <type_traits>

// How well an entity that decides turns its look to its target. docs/gameplay/target-aim.md.
struct SENCHA_COMPONENT("sencha.target_aim")
       SENCHA_SCHEMA("TargetAim")
       SENCHA_SCENE_CHUNK("TAIM")
TargetAim
{
    SENCHA_FIELD("turn_rate") SENCHA_OPTIONAL SENCHA_DEGREES
    SENCHA_LABEL("Turn rate")
    SENCHA_TOOLTIP("How far it turns its look in a second.")
    float TurnRate = 6.2831853f;

    SENCHA_FIELD("error") SENCHA_OPTIONAL SENCHA_DEGREES
    SENCHA_LABEL("Error")
    SENCHA_TOOLTIP("How far off it aims when it first sees its target.")
    float Error = 0.0698132f;

    SENCHA_FIELD("error_settle_seconds") SENCHA_OPTIONAL
    SENCHA_LABEL("Error settles in")
    SENCHA_TOOLTIP("Seconds its target must stay in view for the error to be gone. With zero there is no error.")
    float ErrorSettleSeconds = 1.0f;

    SENCHA_FIELD("lead") SENCHA_OPTIONAL
    SENCHA_LABEL("Lead")
    SENCHA_TOOLTIP("How much of its target's movement it allows for: one aims where the target will be when the shot "
                   "lands, zero where the target is.")
    float Lead = 1.0f;

    SENCHA_FIELD("fire_delay_seconds") SENCHA_OPTIONAL
    SENCHA_LABEL("Fire delay")
    SENCHA_TOOLTIP("Seconds between its look being held and the shot leaving, which it leads by as well.")
    float FireDelaySeconds = 0.0f;

    SENCHA_FIELD("projectile") SENCHA_OPTIONAL
    SENCHA_LABEL("Projectile")
    SENCHA_TOOLTIP("The projectile prefab it aims for, as asset://prefabs/<name>.smap: its speed says how far to lead, "
                   "its gravity how high to aim. Empty aims straight, as for a beam or a blow.")
    InlineString<192> Projectile;

    SENCHA_FIELD("held_by") SENCHA_OPTIONAL
    SENCHA_LABEL("Held by")
    SENCHA_TOOLTIP("While it has this gameplay tag, or one beneath it, its look stays where it is. None never holds it.")
    GameplayTagId HeldBy{};

    // Its look has been turned the way it was placed.
    bool FacedAsPlaced = false;
};

static_assert(std::is_trivially_copyable_v<TargetAim>);

template <>
struct ComponentTraits<TargetAim>
{
    using DerivedComponents = std::tuple<DecisionAgent, LookOrientation, ObservationMemory>;
};

#if !defined(SENCHA_CODEGEN)
#  include <logic/decision/TargetAim.sencha.h>
#endif
