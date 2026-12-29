#pragma once

#include <anatomy/LimbConditions.h>
#include <anatomy/LimbPosing.h>
#include <anatomy/PosedLimbs.h>
#include <anim/KeptWithRig.h>
#include <anim/AnimPosePool.h>
#include <ecs/CachedQuery.h>
#include <jobs/EntityJobs.h>

#include <vector>

class ConsoleRegistry;
class JobSystem;
class LocalCollisionSets;
class Logger;
class PhysicsWorld;
class SystemOrder;
struct FixedLogicContext;
struct PostFixedContext;

// Changes the pose the simulation reads so that each limb an anatomy names does what it is for: feet find the ground,
// and heads and hands follow the goals they are given (docs/gameplay/anatomy.md, "Limbs").
class PoseGoalSystem
{
public:
    struct Services
    {
        const PhysicsWorld* Physics = nullptr;
        const LocalCollisionSets* Openings = nullptr;
        JobSystem* Jobs = nullptr;        // null poses every character inline
        ConsoleRegistry* Console = nullptr; // null keeps the ease times as they are
        Logger* Log = nullptr;
    };

    explicit PoseGoalSystem(const Services& services);

    static void Order(SystemOrder& order);

    // Decides who has PosedLimbs.
    void FixedLogic(FixedLogicContext& ctx);
    void PostFixed(PostFixedContext& ctx);

private:
    struct Posing
    {
        LimbPoseInput Input;
        AnimPosePool::Slot* Slot = nullptr;
    };

    Services Uses;
    KeptWithRig<PosedLimbs> Limbed;
    CachedQuery<Query<Read<AnimRig>, Write<PosedLimbs>>> Posed;
    LimbConditions Conditions;
    EntityJobs Evaluation;
    // Kept between ticks so that a steady crowd allocates nothing.
    std::vector<Posing> Poses{};
    std::vector<LimbPoseScratch> Scratch{}; // one for each worker
};
