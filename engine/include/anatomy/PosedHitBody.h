#pragma once

#include <anim/AnimRigComposition.h>
#include <ecs/ComponentAnnotations.h>
#include <ecs/ComponentTraits.h>
#include <ecs/EntityId.h>
#include <physics/PhysicsTypes.h>

#include <cstdint>
#include <tuple>

class World;

// On every entity whose rig names an anatomy: the body of parts that shots strike, placed where its pose has them.
// PosedHitBodySystem alone writes it (docs/gameplay/anatomy.md).
struct SENCHA_COMPONENT("sencha.posed_hit_body") PosedHitBody
{
    PhysicsBodyId Body{}; // none until there is a pose
    // Who a hit names: the character the rig is on or under.
    EntityId Struck{};
    // Of the AnatomyBinding the parts were made from.
    std::uint64_t BindingGeneration = 0;
};

#if !defined(SENCHA_CODEGEN)
#  include <anatomy/PosedHitBody.sencha.h>
#endif

template <>
struct ComponentTraits<PosedHitBody>
{
    using DerivedComponents = std::tuple<AnimSimulatedPoseConsumer>;

    static void OnRemove(const PosedHitBody& hit, World& world, EntityId entity);
};
