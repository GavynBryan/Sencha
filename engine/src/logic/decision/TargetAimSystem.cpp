#include <logic/decision/TargetAimSystem.h>

#include <abilities/AbilitySystem.h>
#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <controller/Aim.h>
#include <controller/AimFacingSystem.h>
#include <core/logging/LoggingProvider.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <math/SeededPick.h>
#include <math/geometry/3d/ThrowAngle.h>
#include <movement/components/CharacterFacts.h>
#include <navigation/NavTraversal.h>
#include <perception/ObservationMemorySystem.h>
#include <physics/MotionPrediction.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsStepSystem.h>
#include <physics/components/CharacterController.h>
#include <projectile/ProjectileSystem.h>
#include <world/GravityFrame.h>
#include <world/SimulationAuthority.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <numbers>

// Everything a look is worked out from is in the entity's gravity frame, as LookOrientation is.
struct TargetAimSystem::Aimer
{
    const World& Entities;
    EntityId Self;
    GravityFrame Frame;
    Vec3d Eye;

    [[nodiscard]] Vec3d Toward(const Vec3d& point) const { return WorldToFrame(Frame, point - Eye); }
};

namespace
{
    // How long its error stays off in one direction.
    constexpr float kErrorHoldSeconds = 0.4f;
    // Slower than this it is not going anywhere it could face.
    constexpr float kLeastFacingSpeed = 0.5f;

    bool IsHeld(const World& world, EntityId self, const TargetAim& aim)
    {
        const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>();
        const GameplayTagContainer* held = world.TryGetIfRegistered<GameplayTagContainer>(self);
        return aim.HeldBy.IsValid() && tags != nullptr && held != nullptr && held->HasDescendantOf(*tags, aim.HeldBy);
    }

    // A placed character is a child of what it was placed in until its mover binds, and faces nowhere of its own yet.
    bool AwaitsItsMover(const World& world, EntityId self)
    {
        return world.TryGetIfRegistered<CharacterController>(self) != nullptr
            && world.TryGetIfRegistered<Parent>(self) != nullptr;
    }

    // Where a crossing it is making has fixed its line, which it looks along.
    std::optional<Vec3d> AnchorOfCrossing(const World& world, EntityId self)
    {
        const NavAbilityCrossings* crossings = world.TryGetResource<NavAbilityCrossings>();
        if (crossings == nullptr)
            return std::nullopt;
        const auto anchored = std::ranges::find_if(crossings->Active, [&](const NavAbilityCrossing& crossing) {
            return crossing.Agent == self && crossing.Anchored;
        });
        return anchored != crossings->Active.end() ? std::optional(anchored->Anchor) : std::nullopt;
    }

    std::optional<AimAngles> AimAlongMotion(const World& world, EntityId self, const GravityFrame& frame)
    {
        const KinematicState* motion = world.TryGetIfRegistered<KinematicState>(self);
        if (motion == nullptr)
            return std::nullopt;
        const Vec3d velocity = WorldToFrame(frame, motion->Velocity);
        const Vec3d level(velocity.X, 0.0f, velocity.Z);
        return level.Magnitude() >= kLeastFacingSpeed ? std::optional(AimAlong(level)) : std::nullopt;
    }

    // The same for one entity at one tick on every run.
    AimAngles ErrorOf(const TargetAim& aim, float tracked, EntityId self, const FixedSimTime& time)
    {
        if (aim.ErrorSettleSeconds <= 0.0f)
            return {};
        const float size = aim.Error * std::clamp(1.0f - tracked / aim.ErrorSettleSeconds, 0.0f, 1.0f);
        const auto held = static_cast<std::uint32_t>(static_cast<double>(time.TickIndex) * time.DeltaSeconds / kErrorHoldSeconds);
        const float turn = static_cast<float>(SeededPickKey(self.Index, held) % 3600u) / 3600.0f;
        const float bearing = turn * 2.0f * std::numbers::pi_v<float>;
        return { .Yaw = size * std::cos(bearing), .Pitch = size * std::sin(bearing) };
    }
}

TargetAimSystem::TargetAimSystem(const PhysicsWorld& physics, const EngineSchedule& schedule, Logger& log)
    : Physics(physics)
    , Schedule(schedule)
    , Log(log)
{
}

void TargetAimSystem::Order(SystemOrder& order)
{
    // A look settles before the body turns to it and before an ability fires along it.
    order.After<ObservationMemorySystem>();
    order.Before<AimFacingSystem, AbilitySystem>();
}

void TargetAimSystem::Init()
{
    Projectiles = Schedule.Get<ProjectileSystem>();
}

TargetAimSystem::Flight TargetAimSystem::FlightOf(const InlineString<192>& projectile)
{
    if (projectile.Empty() || Projectiles == nullptr)
        return {};
    if (const auto known = std::ranges::find(Flights, projectile, &Flight::Projectile); known != Flights.end())
        return *known;
    const std::optional<Projectile> authored = Projectiles->AuthoredOf(Projectiles->PrefabOf(projectile.View()));
    if (!authored)
        Log.Warn("TargetAim aims for '{}', which is not a projectile prefab, so it leads by no flight", projectile.View());
    return Flights.emplace_back(Flight{ .Projectile = projectile,
                                        .Speed = authored ? authored->Speed : 0.0f,
                                        .GravityScale = authored ? authored->GravityScale : 0.0f });
}

AimAngles TargetAimSystem::AimAtTarget(const Aimer& aimer, const TargetAim& aim, const ObservationMemoryEntry& target)
{
    const Flight flight = FlightOf(aim.Projectile);
    const float gravity = GravityOf(aimer.Entities, aimer.Self).Acceleration().Magnitude() * flight.GravityScale;
    const auto throwTo = [&](const Vec3d& point) {
        const Vec3d toward = aimer.Toward(point);
        return ThrowAngleTo(std::hypot(toward.X, toward.Z), toward.Y, flight.Speed, gravity);
    };
    const float seconds = flight.Speed > 0.0f ? throwTo(target.Position).Seconds : 0.0f;
    const Vec3d predicted = PredictMotion(PhysicsQueries(Physics), target.Position, target.Velocity,
                                          (seconds + aim.FireDelaySeconds) * aim.Lead, target.Subject,
                                          { .Up = UpOf(aimer.Entities, target.Subject) });
    AimAngles wanted = AimAlong(aimer.Toward(predicted));
    if (flight.Speed > 0.0f)
        wanted.Pitch = throwTo(predicted).Pitch;
    return wanted;
}

std::optional<AimAngles> TargetAimSystem::Wanted(const Aimer& aimer, const TargetAim& aim,
                                                 const ObservationMemoryEntry* target, const FixedSimTime& time)
{
    if (const std::optional<Vec3d> anchor = AnchorOfCrossing(aimer.Entities, aimer.Self))
        return AimAlong(aimer.Toward(*anchor));
    if (target == nullptr)
        return AimAlongMotion(aimer.Entities, aimer.Self, aimer.Frame);
    const AimAngles exact = AimAtTarget(aimer, aim, *target);
    const AimAngles off = ErrorOf(aim, target->Tracked, aimer.Self, time);
    return AimAngles{ .Yaw = exact.Yaw + off.Yaw, .Pitch = exact.Pitch + off.Pitch };
}

void TargetAimSystem::FixedLogic(FixedLogicContext& ctx)
{
    World& world = ctx.Entities;
    if (!world.IsRegistered<TargetAim>() || !world.IsRegistered<ObservationMemory>() || !IsSimulationAuthority(world))
        return;
    const float elapsed = static_cast<float>(ctx.Time.DeltaSeconds);
    Aiming.In(world).ForEachChunkIn(ctx.Partitions, [&](auto& view) {
        const auto aims = view.template Write<TargetAim>();
        const auto agents = view.template Read<DecisionAgent>();
        const auto memories = view.template Read<ObservationMemory>();
        const auto transforms = view.template Read<WorldTransform>();
        const auto looks = view.template Write<LookOrientation>();
        for (std::uint32_t row = 0; row < view.Count(); ++row)
        {
            const EntityId self = view.Entity(row);
            TargetAim& aim = aims[row];
            LookOrientation& look = looks[row];
            if (IsHeld(world, self, aim) || (!aim.Placed && AwaitsItsMover(world, self)))
                continue;
            const GravityFrame frame = GravityFrameOf(world, self);
            const Aimer aimer{ .Entities = world, .Self = self, .Frame = frame, .Eye = AimOf(world, self).Origin };
            if (!std::exchange(aim.Placed, true))
                ApplyLook(look, StandingYaw(frame, transforms[row].Value.Rotation), 0.0f);
            const ObservationMemoryEntry* target = FindRemembered(memories[row], agents[row].Target);
            if (const std::optional<AimAngles> wanted = Wanted(aimer, aim, target, ctx.Time))
            {
                const AimAngles turned = StepAim({ look.Yaw, look.Pitch }, *wanted, aim.TurnRate * elapsed);
                ApplyLook(look, turned.Yaw, turned.Pitch);
            }
        }
    });
}

void RegisterTargetAim(EngineSchedule& schedule, LoggingProvider& logging)
{
    const PhysicsStepSystem* physics = schedule.Get<PhysicsStepSystem>();
    assert(physics != nullptr && "RegisterTargetAim needs RegisterPhysics first");
    if (physics != nullptr)
        schedule.Register<TargetAimSystem>(physics->GetSimulation(), schedule, logging.GetLogger<TargetAimSystem>());
}
