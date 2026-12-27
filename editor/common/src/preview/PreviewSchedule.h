#pragma once

#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <core/config/EngineConfig.h>
#include <ecs/StoragePartitionSet.h>
#include <runtime/RuntimeFrameLoop.h>
#include <time/SimClock.h>

// The systems a preview registers, run one phase at a time over everything in its World.
class PreviewSchedule
{
public:
    PreviewSchedule() { Everything.Add(StoragePartitionId::Default()); }

    EngineSchedule Systems;

    [[nodiscard]] const StoragePartitionSet& Partitions() const { return Everything; }

    void RunLogic(World& world, FixedSimTime time)
    {
        auto context = ContextOf<FixedLogicContext>(world, time);
        Systems.RunFixedLogic(context);
    }
    void RunPhysics(World& world, FixedSimTime time)
    {
        auto context = ContextOf<PhysicsContext>(world, time);
        Systems.RunPhysics(context);
    }
    void RunPostFixed(World& world, FixedSimTime time)
    {
        auto context = ContextOf<PostFixedContext>(world, time);
        Systems.RunPostFixed(context);
    }

private:
    template<typename Context>
    [[nodiscard]] Context ContextOf(World& world, FixedSimTime time)
    {
        return Context{ .Config = Config, .Runtime = Frames, .Time = time, .Entities = world, .Partitions = Everything };
    }

    EngineConfig Config;
    RuntimeFrameLoop Frames;
    StoragePartitionSet Everything;
};
