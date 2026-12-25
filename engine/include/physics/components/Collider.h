#pragma once

#include <ecs/ComponentAnnotations.h>
#include <gameplay_tags/GameplayTagId.h>
#include <physics/CollisionProfiles.h>
#include <physics/CollisionShapeSchema.h>
#include <physics/PhysicsTypes.h>

//=============================================================================
// Collider
//
// Data-only ECS component. Gives an entity a collision volume. Its body's
// motion comes from a sibling RigidBody (static world geometry if absent); its
// collision layer is derived from that motion plus IsTrigger, so it is not
// authored here. The cooked-mesh shape used for static brush collision is added
// with the cook path (a CollisionShape asset handle alongside the primitive);
// that handle is runtime state and never persists.
//=============================================================================
struct SENCHA_COMPONENT("sencha.physics.collider")
       SENCHA_SCHEMA("collider")
       SENCHA_SCENE_CHUNK("COLL")
Collider
{
    // A valid Mesh (a cooked shape resolved into the CollisionShapeCache, the
    // static-brush-collision case) takes precedence over the inline primitive
    // Shape used by authored/runtime colliders.
    SENCHA_FIELD("shape")
    CollisionShape Shape{};
    CollisionShapeHandle Mesh{};
    SENCHA_FIELD("is_trigger")
    SENCHA_LABEL("Sensor")
    SENCHA_TOOLTIP("Reports what overlaps it instead of blocking.")
    bool IsTrigger = false;
    SENCHA_FIELD("friction")
    SENCHA_TOOLTIP("How much it grips what slides on it. A contact uses the square root of both surfaces' product.")
    float Friction = kDefaultBodyFriction;
    SENCHA_FIELD("restitution")
    SENCHA_LABEL("Bounce")
    SENCHA_TOOLTIP("How much of an impact's speed comes back, from 0 to 1. A contact uses the higher of both surfaces'.")
    float Restitution = kDefaultBodyRestitution;
    SENCHA_FIELD("surface")
    SENCHA_OPTIONAL
    SENCHA_TOOLTIP("A gameplay tag for what it is made of, such as surface.metal, for sounds and effects to go by.")
    GameplayTagId SurfaceKind{};
    SENCHA_FIELD("profile")
    SENCHA_OPTIONAL
    SENCHA_TOOLTIP("What it is and what it meets. None is World for what never moves and Prop for what does.")
    CollisionProfileId Profile{};

    friend bool operator==(const Collider&, const Collider&) = default;
};

#if !defined(SENCHA_CODEGEN)
#  include <physics/components/Collider.sencha.h>
#endif
