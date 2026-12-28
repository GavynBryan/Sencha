#include <controller/AimFacingSystem.h>

#include <controller/LookOrientation.h>
#include <time/ActorTimeSystem.h>
#include <world/GravityFrame.h>

void AimFacingSystem::FixedLogic(FixedLogicContext& ctx)
{
    World& world = ctx.Entities;
    if (!world.IsRegistered<LookOrientation>() || !world.IsRegistered<AimFacing>()
        || !world.IsRegistered<LocalTransform>())
    {
        return;
    }

    Facing.In(world).ForEachChunkIn(ctx.Partitions, [&world](auto& view)
    {
        auto transforms = view.template Write<LocalTransform>();
        auto orientations = view.template Read<LookOrientation>();
        const auto frames = view.template TryRead<GravityFrame>();
        for (std::uint32_t index = 0; index < view.Count(); ++index)
        {
            if (IsActorStopped(world, view.Entity(index)))
                continue;
            // The raw running total, not a wrapped one: this is the angle the
            // camera builds its own pose from, and a body that folded it into a
            // circle would face a hair away from the view it shares an aim with
            // wherever the two conventions disagreed.
            transforms[index].Value.Rotation = StandingRotation(
                GravityFrameAt(frames, index), orientations[index].Yaw);
        }
    });
}
