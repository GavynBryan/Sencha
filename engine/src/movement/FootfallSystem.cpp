#include <movement/FootfallSystem.h>

#include <app/GameContexts.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>

bool Stepped(const StrideCycle& stride)
{
    return (stride.Position < 0.5f) != (stride.PreviousPosition < 0.5f);
}

std::optional<Footfall> FootfallOf(const Footfalls& authored, float secondsOffGround,
                                   const SupportState& support, const Vec3d& velocity, const StrideCycle& stride)
{
    if (support.Kind != SupportKind::Stable)
        return std::nullopt;
    Footfall footfall{ .Point = support.ContactPoint, .Normal = support.Normal, .SurfaceKind = support.SurfaceKind };
    const float intoGround = (support.SurfaceVelocity - velocity).Dot(support.Normal);
    if (secondsOffGround >= kLeastSecondsFalling && intoGround >= authored.LeastLandSpeed)
    {
        footfall.Cause = FootfallCause::Landing;
        footfall.Speed = intoGround;
        return footfall;
    }
    if (!Stepped(stride))
        return std::nullopt;
    footfall.Speed = stride.GroundSpeed;
    return footfall;
}

void FootfallSystem::PostFixed(PostFixedContext& ctx)
{
    StepImpl(ctx.Entities, &ctx.Partitions, static_cast<float>(ctx.Time.DeltaSeconds));
}

void FootfallSystem::Step(World& world, float tickSeconds)
{
    StepImpl(world, nullptr, tickSeconds);
}

void FootfallSystem::StepImpl(World& world, const StoragePartitionSet* partitions, float tickSeconds)
{
    if (!world.IsRegistered<Footfalls>() || !world.IsRegistered<StrideCycle>() || !world.IsRegistered<SupportState>()
        || !world.IsRegistered<MotionRequest>())
        return;
    if (!world.HasResource<FootfallLog>())
        world.AddResource<FootfallLog>();
    std::vector<Footfall>& rows = world.GetResource<FootfallLog>().Rows;
    rows.clear();
    const auto visit = [&rows, tickSeconds](auto& view)
    {
        const auto authored = view.template Read<Footfalls>();
        auto states = view.template Write<FootfallState>();
        const auto strides = view.template Read<StrideCycle>();
        const auto supports = view.template Read<SupportState>();
        const auto requests = view.template Read<MotionRequest>();
        for (std::uint32_t i = 0; i < view.Count(); ++i)
        {
            const float offGround = states[i].SecondsOffGround;
            states[i].SecondsOffGround = supports[i].Kind == SupportKind::Stable ? 0.0f : offGround + tickSeconds;
            if (std::optional<Footfall> footfall =
                    FootfallOf(authored[i], offGround, supports[i], requests[i].Velocity, strides[i]))
            {
                footfall->Entity = view.Entity(i);
                rows.push_back(*footfall);
            }
        }
    };
    if (partitions != nullptr)
        Characters.In(world).ForEachChunkIn(*partitions, visit);
    else
        Characters.In(world).ForEachChunk(visit);
}
