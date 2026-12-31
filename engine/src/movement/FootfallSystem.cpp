#include <movement/FootfallSystem.h>

#include <app/GameContexts.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <time/ActorTimeSystem.h>

#include <utility>

namespace
{
FootfallState After(const FootfallState& before, const SupportState& support, float ownSeconds)
{
    if (support.Kind == SupportKind::Stable)
        return { .Stood = true, .Point = support.ContactPoint, .Normal = support.Normal, .SurfaceKind = support.SurfaceKind };
    FootfallState after = before;
    after.Jumped = false;
    after.SecondsOffGround += ownSeconds;
    return after;
}

std::optional<Footfall> JumpFrom(const FootfallState& stood)
{
    if (!stood.Stood)
        return std::nullopt;
    return Footfall{ .Cause = FootfallCause::Jump, .Point = stood.Point, .Normal = stood.Normal,
                     .SurfaceKind = stood.SurfaceKind };
}
} // namespace

bool Stepped(const StrideCycle& stride)
{
    return (stride.Position < 0.5f) != (stride.PreviousPosition < 0.5f);
}

std::optional<Footfall> FootfallOf(const Footfalls& authored, float secondsOffGround,
                                   const SupportState& support, const StrideCycle& stride)
{
    if (support.Kind != SupportKind::Stable)
        return std::nullopt;
    Footfall footfall{ .Point = support.ContactPoint, .Normal = support.Normal, .SurfaceKind = support.SurfaceKind };
    if (secondsOffGround >= kLeastSecondsOffGround && support.ArrivalSpeed >= authored.LeastLandSpeed)
    {
        footfall.Cause = FootfallCause::Landing;
        footfall.Speed = support.ArrivalSpeed;
        return footfall;
    }
    if (!Stepped(stride))
        return std::nullopt;
    footfall.Speed = stride.GroundSpeed;
    return footfall;
}

void NoteJumped(World& world, EntityId character, bool jumped)
{
    if (FootfallState* state = world.IsRegistered<FootfallState>() ? world.TryGet<FootfallState>(character) : nullptr)
        state->Jumped = jumped;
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
    if (!world.IsRegistered<Footfalls>() || !world.IsRegistered<StrideCycle>()
        || !world.IsRegistered<SupportState>())
        return;
    world.EnsureResource<FootfallLog>();
    std::vector<Footfall>& rows = world.GetResource<FootfallLog>().Rows;
    rows.clear();
    const auto visit = [&world = std::as_const(world), &rows, tickSeconds](auto& view)
    {
        const auto authored = view.template Read<Footfalls>();
        auto states = view.template Write<FootfallState>();
        const auto strides = view.template Read<StrideCycle>();
        const auto supports = view.template Read<SupportState>();
        for (std::uint32_t i = 0; i < view.Count(); ++i)
        {
            const FootfallState before = states[i];
            const float ownSeconds = tickSeconds * static_cast<float>(ActorScaleNow(world, view.Entity(i)));
            states[i] = After(before, supports[i], ownSeconds);
            if (std::optional<Footfall> footfall = before.Jumped
                    ? JumpFrom(before)
                    : FootfallOf(authored[i], before.SecondsOffGround, supports[i], strides[i]))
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
