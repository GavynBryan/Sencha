#pragma once

#include <anim/AnimRigComposition.h>
#include <ecs/ComponentAnnotations.h>
#include <ecs/ComponentTraits.h>
#include <ecs/EntityId.h>
#include <physics/PhysicsTypes.h>

#include <cstdint>
#include <tuple>

class PhysicsWorld;
class World;

// On every entity whose rig names an anatomy: the body of parts that shots strike, placed where its pose has them.
// PosedHitBodySystem alone writes it (docs/gameplay/anatomy.md).
struct SENCHA_COMPONENT("sencha.posed_hit_body") PosedHitBody
{
    PhysicsBodyId Body{}; // none until there is a pose
    // The character's capsule, while it is the parts and not it that shots strike.
    PhysicsBodyId Capsule{};
    // Who a hit names: the character the rig is on or under.
    EntityId Struck{};
    // Of the AnatomyBinding the parts were made from.
    std::uint64_t BindingGeneration = 0;
};

// Set by the system that places them, for what takes one from an entity that is going.
struct PosedHitBodyPhysics
{
    PhysicsWorld* Simulation = nullptr;
};

// Takes the parts out of the world and lets shots strike the capsule again.
void ReleaseParts(PhysicsWorld& simulation, PosedHitBody& hit);

#if !defined(SENCHA_CODEGEN)
#  include <anatomy/PosedHitBody.sencha.h>
#endif

template <>
struct ComponentTraits<PosedHitBody>
{
    using DerivedComponents = std::tuple<AnimSimulatedPoseConsumer>;

    static void OnRemove(const PosedHitBody& hit, World& world, EntityId entity);
};
