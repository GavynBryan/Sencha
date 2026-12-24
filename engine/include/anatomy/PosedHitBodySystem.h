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
class Logger;
class PhysicsWorld;
class SystemOrder;
struct AnatomyBinding;
struct FixedLogicContext;
struct PhysicsContext;
struct PostFixedContext;
struct SkeletonData;
struct ZoneResidencyContext;

// Owns the parts of every posed character whose rig names an anatomy, and whether shots strike its capsule: they do
// until the parts are there and again once they are gone (docs/gameplay/anatomy.md).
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

    // Of the last tick: characters struck on their capsule because the physics world had no room for their parts.
    [[nodiscard]] std::uint32_t Refused() const { return RefusedThisTick; }

private:
    struct PosedParts
    {
        const AnatomyBinding* Anatomy = nullptr;
        const SkeletonData* Skeleton = nullptr;
        std::span<const Transform3f> Pose{}; // each joint from its parent
    };

    // What binds and poses are read from; it does not outlast the pass.
    struct Sources;

    [[nodiscard]] std::optional<PosedParts> PartsOf(const Sources& sources, EntityId entity, const AnimRig& rig,
                                                    const AnimPoseState* pose);
    void Update(const World& world, EntityId entity, const std::optional<PosedParts>& parts, PosedHitBody& hit);
    void PlaceJoints(const PosedParts& parts, const Vec3d& scale);
    [[nodiscard]] PhysicsBodyId MakeBody(const AnatomyBinding& anatomy, const Transform3f& at, EntityId struck);
    void SettleCapsule(const World& world, PosedHitBody& hit);
    void Relocate(World& world, EntityId entity);

    Services Uses;
    World* Installed;
    CachedQuery<Query<Read<AnimRig>, Without<PosedHitBody>>> Rigged;
    CachedQuery<Query<Read<AnimRig>, With<PosedHitBody>>> Struck;
    CachedQuery<Query<Without<AnimRig>, With<PosedHitBody>>> Orphans;
    CachedQuery<Query<Write<PosedHitBody>>> Bodies;
    CachedQuery<Query<Read<AnimRig>, Write<PosedHitBody>>> Posed;
    // Where this tick's physics ran: a character elsewhere has neither a capsule nor parts.
    StoragePartitionSet Simulated;
    AnimDiagnosticLog Diagnostics;
    RepeatedFailureLog Refusals;
    std::uint32_t RefusedThisTick = 0;
    // Kept between characters so that placing one allocates nothing.
    std::vector<Mat4> Joints;
    std::vector<Transform3f> Places;
};
