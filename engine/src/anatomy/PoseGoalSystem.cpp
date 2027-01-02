#include <anatomy/PoseGoalSystem.h>

#include <anatomy/AnatomyBinding.h>
#include <anatomy/LimbAims.h>
#include <anatomy/PosedAnatomy.h>
#include <anatomy/PosedHitBodySystem.h>
#include <anim/AnimClock.h>
#include <anim/AnimPoseJobs.h>
#include <anim/AnimPoseSystem.h>
#include <anim/AnimPresentationPoseSystem.h>
#include <anim/AnimRigCompositionSystem.h>
#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <core/console/CVarRead.h>
#include <core/console/ConsoleRegistry.h>
#include <ecs/World.h>
#include <jobs/ForEachIndex.h>
#include <time/ActorTimeSystem.h>

#include <optional>

namespace
{
struct EaseSetting
{
    const char* Name;
    const char* Help;
    float LimbEaseTimes::*Time;
};

constexpr EaseSetting kEaseSettings[] = {
    { "anim.goal.plant_seconds", "How long a foot, and the body over it, takes to make up most of a change in the ground.",
      &LimbEaseTimes::Plant },
    { "anim.goal.reach_seconds", "How long a hand takes to make up most of the way to what it reaches for.",
      &LimbEaseTimes::Reach },
    { "anim.goal.look_seconds", "How long a head takes to make up most of the way to what it looks at.",
      &LimbEaseTimes::Look },
};

void RegisterEaseSettings(ConsoleRegistry& console)
{
    for (const EaseSetting& setting : kEaseSettings)
    {
        const double seconds = LimbEaseTimes{}.*setting.Time;
        (void)console.RegisterCVar({ .Name = setting.Name, .Owner = "engine", .Type = CVarType::Double,
                                     .DefaultValue = seconds, .CurrentValue = seconds, .Flags = CVarFlags::None,
                                     .Help = setting.Help, .Source = { "engine" }, .Min = 0.0, .Max = 5.0 });
    }
}

LimbEaseTimes EaseTimesOf(const ConsoleRegistry* console)
{
    LimbEaseTimes times;
    for (const EaseSetting& setting : kEaseSettings)
        times.*setting.Time = ReadCVarFloat(console, setting.Name, times.*setting.Time);
    return times;
}
} // namespace

PoseGoalSystem::PoseGoalSystem(const Services& services)
    : Uses(services)
    , Scratch(ForEachIndexWorkers(services.Jobs))
{
    if (Uses.Console != nullptr)
        RegisterEaseSettings(*Uses.Console);
}

void PoseGoalSystem::Order(SystemOrder& order)
{
    order.Before<AnimRigCompositionSystem>();
    order.After<AnimPoseSystem>();
    order.BeforeIfPresent<AnimPresentationPoseSystem>();
    order.BeforeIfPresent<PosedHitBodySystem>();
}

void PoseGoalSystem::FixedLogic(FixedLogicContext& ctx)
{
    World& world = ctx.Entities;
    AnimRigBindings* rigs = world.TryGetResource<AnimRigBindings>();
    AnatomyBindings* anatomies = world.TryGetResource<AnatomyBindings>();
    if (rigs == nullptr || anatomies == nullptr || !world.IsRegistered<PosedLimbs>() || !world.IsRegistered<AnimRig>())
        return;
    Limbed.Settle(world, ctx.Partitions, *rigs, [&](const AnimBoundRig& rig) {
        const AnatomyBinding* anatomy =
            rig.Anatomy.IsValid() ? anatomies->Resolve(rig.Anatomy, rig.Skeleton, world) : nullptr;
        return anatomy != nullptr && !anatomy->Limbs.empty();
    });
}

void PoseGoalSystem::PostFixed(PostFixedContext& ctx)
{
    World& world = ctx.Entities;
    std::optional<PosedAnatomies> posed = PosedAnatomies::In(world);
    if (!posed || !world.IsRegistered<PosedLimbs>() || !world.IsRegistered<AnimRig>())
        return;

    const LimbAimSources sources{ .Entities = world, .Posed = *posed, .Conditions = Conditions, .Physics = Uses.Physics,
                                  .Openings = Uses.Openings, .Log = Uses.Log,
                                  .Clock = AnimClockAt(world, ctx.Time.TickIndex), .TickSeconds = ctx.Time.DeltaSeconds };
    const LimbEaseTimes times = EaseTimesOf(Uses.Console);
    Poses.clear();
    Posed.In(world).ForEachChunkIn(ctx.Partitions, [&](auto& view) {
        const auto rigs = view.template Read<AnimRig>();
        auto states = view.template Write<PosedLimbs>();
        for (std::uint32_t i = 0; i < view.Count(); ++i)
        {
            const EntityId entity = view.Entity(i);
            const std::optional<PosedAnatomy> figure = posed->Of(entity, rigs[i].Rig);
            if (!figure)
                continue;
            if (states[i].BindingGeneration != figure->Anatomy->Generation)
                states[i] = { .BindingGeneration = figure->Anatomy->Generation };
            const double scale = ActorScaleValue(ActorScaleOnTick(world, entity, sources.Clock.For(entity)));
            Poses.push_back({ .Input = { .Anatomy = figure->Anatomy, .Skeleton = figure->Skeleton,
                                         .Pose = figure->Slot->Simulated.Current, .State = &states[i],
                                         .Seconds = static_cast<float>(ctx.Time.DeltaSeconds * scale), .Times = times },
                              .Slot = figure->Slot });
            AimLimbs(sources, entity, *figure, Poses.back().Input);
        }
    });
    // Only now: a limb may reach for a joint of a character posed before it.
    const auto count = static_cast<std::uint32_t>(Poses.size());
    ForEachIndex(count > kPosesPerJob ? Uses.Jobs : nullptr, count, kPosesPerJob,
                 [&](std::uint32_t at, std::size_t worker) {
                     Posing& figure = Poses[at];
                     PoseLimbs(figure.Input, Scratch[worker]);
                     ++figure.Slot->Revision;
                 });
}
