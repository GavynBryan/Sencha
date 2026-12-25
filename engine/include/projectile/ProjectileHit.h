#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <ecs/EntityId.h>
#include <gameplay_tags/GameplayTagId.h>
#include <math/Vec.h>

//=============================================================================
// ProjectileHit
//
// Something was struck: delivered at the entity struck, for whatever responses
// it has (docs/gameplay/responses.md). The kind is the projectile's hit kind, so
// a response that should answer one kind of shot reads a tag rather than a
// different event. Splash is not a strike, and is not delivered.
//
// The occurrence does not need a projectile to make it. A hitscan weapon that
// means the same thing to what it hits delivers the same struct, with no
// projectile entity.
//=============================================================================
struct SENCHA_EVENT("projectile.hit")
       SENCHA_EVENT_INSTIGATOR("instigator")
       SENCHA_LABEL("Struck by projectile")
       SENCHA_PHRASE("{source} is struck by a projectile[ from {instigator}][ of kind {kind}]")
       SENCHA_CATEGORY("Projectiles")
       SENCHA_DESCRIPTION("A projectile struck this entity directly. Splash is not a strike.")
ProjectileHit
{
    SENCHA_FIELD("instigator")
    SENCHA_LABEL("Instigator")
    SENCHA_TOOLTIP("Who launched it.")
    EntityId Instigator{};

    SENCHA_FIELD("projectile")
    SENCHA_LABEL("Projectile")
    SENCHA_TOOLTIP("What struck, while it lasts.")
    EntityId Projectile{};

    SENCHA_FIELD("kind")
    SENCHA_LABEL("Kind")
    SENCHA_TOOLTIP("The projectile's hit kind.")
    GameplayTagId Kind{};

    SENCHA_FIELD("point")
    SENCHA_LABEL("Point")
    SENCHA_TOOLTIP("Where it struck.")
    Vec3d Point = Vec3d::Zero();

    SENCHA_FIELD("normal")
    SENCHA_LABEL("Normal")
    SENCHA_TOOLTIP("The struck surface's normal.")
    Vec3d Normal = Vec3d::Zero();

    SENCHA_FIELD("region")
    SENCHA_LABEL("Region")
    SENCHA_TOOLTIP("The struck entity's hit region; none when it has none there.")
    GameplayTagId Region{};

    SENCHA_FIELD("surface")
    SENCHA_LABEL("Surface")
    SENCHA_TOOLTIP("What it is made of where it was struck; none when nothing says.")
    GameplayTagId SurfaceKind{};
};

#if !defined(SENCHA_CODEGEN)
#  include <projectile/ProjectileHit.sencha.h>
#endif
