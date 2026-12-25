#pragma once

#include <anatomy/PosedHitBody.h>
#include <anim/AnimDiagnosticLog.h>
#include <anim/AnimPoseState.h>
#include <anim/AnimRig.h>
#include <core/logging/RepeatedFailureLog.h>
#include <ecs/CachedQuery.h>
#include <ecs/StoragePartitionSet.h>
#include <math/Mat.h>
#include <math/geometry/3d/Transform3d.h>
#include <physics/BodyParts.h>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

class CharacterMoverPool;
class CharacterPartsBodies;
class Logger;
class PhysicsWorld;
class SystemOrder;
struct AnatomyBinding;
struct FixedLogicContext;
struct PhysicsContext;
struct PostFixedContext;
struct SkeletonData;
struct ZoneResidencyContext;

// Keeps the parts of every posed character whose rig names an anatomy where its pose has them
// (docs/gameplay/anatomy.md).
class PosedHitBodySystem
{
public:
    struct Services
    {
        PhysicsWorld* Physics = nullptr;
        const CharacterMoverPool* Movers = nullptr;
        Logger* Log = nullptr;
    };

    PosedHitBodySystem(World& world, const Services& services);
    ~PosedHitBodySystem();

    PosedHitBodySystem(const PosedHitBodySystem&) = delete;
    PosedHitBodySystem& operator=(const PosedHitBodySystem&) = delete;

    static void Order(SystemOrder& order);

    // Decides who has a PosedHitBody, before rigs are composed for whoever reads their poses.
    void FixedLogic(FixedLogicContext& ctx);
    void ZoneResidency(ZoneResidencyContext& ctx);
    // After movers are made: a new one is struck by shots until it is told otherwise.
    void Physics(PhysicsContext& ctx);
    void PostFixed(PostFixedContext& ctx);

    // Of the last tick: rigs whose parts are not struck because the physics world had no room for them.
    [[nodiscard]] std::uint32_t Refused() const { return RefusedThisTick; }

private:
    struct PosedAnatomy
    {
        const AnatomyBinding* Anatomy = nullptr;
        const SkeletonData* Skeleton = nullptr;
        std::span<const Transform3f> Pose{}; // each joint from its parent
    };

    // What binds and poses are read from; it does not outlast the pass.
    struct Sources;

    [[nodiscard]] std::optional<PosedAnatomy> PosedAnatomyOf(Sources& sources, EntityId entity, const AnimRig& rig,
                                                    const AnimPoseState* pose);
    void Update(const World& world, EntityId entity, const std::optional<PosedAnatomy>& parts, PosedHitBody& hit);
    void Release(PosedHitBody& hit);
    [[nodiscard]] PhysicsBodyId MakeBody(const World& world, const AnatomyBinding& anatomy, const Transform3f& at,
                                         EntityId struck);
    void Relocate(World& world, EntityId entity);

    Services Uses;
    World* Installed;
    CharacterPartsBodies& PartsBodies;
    CachedQuery<Query<Read<AnimRig>, Without<PosedHitBody>>> Rigged;
    CachedQuery<Query<Read<AnimRig>, With<PosedHitBody>>> RiggedAndStruck;
    CachedQuery<Query<Without<AnimRig>, With<PosedHitBody>>> Orphans;
    CachedQuery<Query<Write<PosedHitBody>>> EveryHitBody;
    CachedQuery<Query<Read<AnimRig>, Write<PosedHitBody>>> Posed;
    // Where this tick's physics ran: a character elsewhere has neither a capsule nor parts.
    StoragePartitionSet Simulated;
    AnimDiagnosticLog Diagnostics;
    RepeatedFailureLog Refusals;
    std::uint32_t RefusedThisTick = 0;
    // Until the next tick, so that nobody else's parts are made only to be refused.
    bool NoRoom = false;
    // Kept between characters so that placing one allocates nothing.
    std::vector<Mat4> Joints;
    std::vector<Transform3f> Places;
};
