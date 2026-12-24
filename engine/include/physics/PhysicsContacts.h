#pragma once

#include <cstdint>
#include <functional>

#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <physics/PhysicsTypes.h>

// Two solid bodies meeting at a place. The lower entity is first, then the lower
// body id. A body made without an entity has none alive here: its body id names it.
struct BodyContact
{
    EntityId FirstEntity{};
    EntityId SecondEntity{};
    PhysicsBodyId FirstBody{};
    PhysicsBodyId SecondBody{};
    Vec3d Point = Vec3d::Zero();
    // Unit length, from the first body towards the second.
    Vec3d Normal = Vec3d::Zero();
    // What each is made of where they meet; none where nothing says.
    GameplayTagId FirstSurfaceKind{};
    GameplayTagId SecondSurfaceKind{};
};

enum class ContactTransition : uint8_t
{
    Began = 0,
    Persisted = 1,
    Ended = 2,
};

// One pair of bodies over one step, at its strongest contact; an ended pair keeps
// the place it was last reported at (docs/physics/rigid-bodies.md, "Contact events").
struct ContactEvent
{
    BodyContact Contact;
    ContactTransition Transition = ContactTransition::Began;
    // Newton seconds along the normal, estimated before the solver runs as if nothing
    // else touched either body. Through a link it is what the solver applied.
    float EstimatedImpulse = 0.0f;
};

// A body that moved into a character (docs/physics/rigid-bodies.md, "Blows on a character").
struct CharacterBlow
{
    EntityId Character{};
    EntityId Body{};
    Vec3d Point = Vec3d::Zero();
    // Newton seconds, on the character.
    Vec3d Impulse = Vec3d::Zero();
};

// False lets the two bodies pass through each other at this contact. Called inside
// the step, so it must be pure and touch no world; asked again only once the bodies
// move against each other (docs/physics/rigid-bodies.md, "Contact predicate").
using ContactPredicate = std::function<bool(const BodyContact&)>;
