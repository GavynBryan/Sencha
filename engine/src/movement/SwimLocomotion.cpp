#include <movement/SwimLocomotion.h>

#include <app/GameContexts.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <math/geometry/3d/ClampedToLength.h>
#include <math/geometry/3d/Plane.h>
#include <math/geometry/3d/UnitOr.h>
#include <movement/CharacterRoom.h>
#include <movement/LocomotionMode.h>
#include <movement/MovementIntent.h>
#include <movement/MovementStep.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/CharacterMovement.h>
#include <movement/components/MovementTuning.h>
#include <physics/CharacterMoverPool.h>
#include <physics/FluidQuery.h>
#include <physics/components/CharacterController.h>
#include <world/SimulationTimeline.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace
{
    // Where a swimmer pushes, up to a length of one and no further up than `mostLift`. A jump goes up
    // whichever way it looks.
    Vec3d SwimWish(const MovementIntent& intent, const Vec3d& up, float mostLift)
    {
        const Vec3d across = ProjectOntoPlane(intent.WishDir, up);
        const float strength = std::min(across.Magnitude(), 1.0f);
        const float rise = strength * std::clamp(intent.WishRise, -1.0f, 1.0f);
        const float lift = intent.Jump ? 1.0f : rise;
        const Vec3d level = UnitOr(across, Vec3d::Zero()) * std::sqrt(strength * strength - rise * rise);
        return ClampedToLength(level + up * std::min(lift, mostLift), 1.0f);
    }

    // How much of its weight a body with `under` of it in the fluid falls with: all of it out of the
    // fluid, none where it floats, and below zero, so that it rises, deeper than that. What lifts it
    // there is the part still out, so one wholly under stays where it stops. A profile's `floats` is above 0.
    float WeightLeft(float under, float floats)
    {
        const float left = 1.0f - under / floats;
        return under <= floats ? left : left * (1.0f - under) / (1.0f - floats);
    }

    // Whether the body is against something along `ahead` that it would clear `rise` higher.
    bool ClearsLedge(const World& world, CharacterMoverPool* movers, EntityId entity,
                     const CharacterController& shape, const Vec3d& up, const Vec3d& ahead, const Vec3d& rise)
    {
        const LocalTransform* pose = world.TryGetIfRegistered<LocalTransform>(entity);
        if (movers == nullptr || pose == nullptr)
            return false;
        const Vec3d at = pose->Value.Position;
        const StaticCollisionSource around = movers->StaticCollisionOf(world, entity, ahead + rise);
        const auto roomAt = [&](const Vec3d& centre) {
            return CharacterHasRoomAt(movers->Physics(), entity, shape, up, centre, around);
        };
        return !roomAt(at + ahead) && roomAt(at + rise) && roomAt(at + rise + ahead);
    }

    // The up speed that brings a swimmer's feet ClimbOutHeight over the surface, where the wish presses
    // it against a ledge no higher. It swims at that speed until it leaves the mode, and is thrown from there.
    std::optional<float> ClimbOutSpeed(const World& world, EntityId entity, const LocomotionStepInput& input,
                                       const SwimTuning& swim, float immersion, const Vec3d& up, float gravity)
    {
        const CharacterController* shape = world.TryGetIfRegistered<CharacterController>(entity);
        const Vec3d toward = UnitOr(ProjectOntoPlane(input.IntentInWorld.WishDir, up), Vec3d::Zero());
        if (!input.IntentInWorld.Jump || immersion >= 1.0f || shape == nullptr || toward == Vec3d::Zero())
            return std::nullopt;
        const Vec3d rise = up * (immersion * shape->Height + swim.ClimbOutHeight);
        if (!ClearsLedge(world, input.Movers, entity, *shape, up, toward * shape->Radius, rise))
            return std::nullopt;
        return std::sqrt(2.0f * gravity * (swim.LeaveImmersion * shape->Height + swim.ClimbOutHeight));
    }
}

LocomotionModeId SwimModeFor(const World& world, EntityId entity)
{
    const LocomotionModeId current = world.TryGet<CharacterMovement>(entity)->Mode;
    const LocomotionModeRegistry* modes = world.TryGetResource<LocomotionModeRegistry>();
    if (modes == nullptr || !modes->SwimMode().IsValid()
        || (current != modes->FreeMode() && current != modes->SwimMode()))
        return current;
    const Immersion* immersion = world.TryGetIfRegistered<Immersion>(entity);
    const ResolvedMovementTuning* tuning = world.TryGetIfRegistered<ResolvedMovementTuning>(entity);
    if (immersion == nullptr || tuning == nullptr)
        return current;
    if (!tuning->Swim.has_value())
        return modes->FreeMode();
    if (immersion->Fraction >= tuning->Swim->EnterImmersion)
        return modes->SwimMode();
    return immersion->Fraction >= tuning->Swim->LeaveImmersion ? current : modes->FreeMode();
}

LocomotionOutput StepSwimLocomotion(const World& world, EntityId entity, const LocomotionStepInput& input)
{
    const ResolvedMovementTuning& tuning = input.Tuning;
    // A character another system put in the mode swims as one whose profile says nothing.
    const SwimTuning swim = tuning.Swim.value_or(SwimTuning{});
    const Immersion* held = world.TryGetIfRegistered<Immersion>(entity);
    const Immersion immersion = held != nullptr ? *held : Immersion{};
    const float dt = input.DeltaSeconds;

    LocomotionOutput output;
    output.UpAxis = input.Fall.Up;
    output.GravityScale = tuning.GravityScale;
    output.SpeedLimit = tuning.SpeedLimit;
    output.AllowGroundSnap = false;

    const Vec3d flow = FluidFlowOf(world, immersion.Volume) * input.CarryScale;
    Vec3d velocity = input.Motion.Velocity - flow;
    // Its arms find no hold on the air, so it pushes no higher than it floats.
    const float mostLift = immersion.Fraction < swim.FloatImmersion ? 0.0f : 1.0f;
    const Vec3d wish = SwimWish(input.IntentInWorld, output.UpAxis, mostLift);
    movement::AccelerateToward(velocity, wish, tuning.MaxSpeed, tuning.WishSpeedCap, tuning.Acceleration, dt);
    velocity *= movement::KeptThroughDrag(tuning.Drag, dt);

    const Vec3d weight = input.Fall.Acceleration() * tuning.GravityScale;
    velocity += weight * (WeightLeft(immersion.Fraction, swim.FloatImmersion) * dt);

    // A climb throws it up, and the ground holds up what stands on it.
    const auto riseAtLeast = [&](float speed) {
        velocity += output.UpAxis * std::max(0.0f, speed - velocity.Dot(output.UpAxis));
    };
    if (const std::optional<float> climb = ClimbOutSpeed(world, entity, input, swim, immersion.Fraction,
                                                         output.UpAxis, weight.Magnitude()))
        riseAtLeast(*climb);
    const bool stands = input.Support.Kind == SupportKind::Stable;
    const Vec3d ground = stands ? input.Support.SurfaceVelocity : Vec3d::Zero();
    if (stands)
        riseAtLeast((ground - flow).Dot(output.UpAxis));

    // Composition adds the ground's carry to what stands on it, and this one is carried by the fluid.
    output.Velocity = velocity + flow - ground;
    return output;
}

void SwimModeRequestSystem::FixedLogic(FixedLogicContext& ctx)
{
    World& world = ctx.Entities;
    const World& reader = world;
    if (!world.IsRegistered<Immersion>() || !world.IsRegistered<CharacterMovement>())
        return;
    Moving.clear();
    reader.ForEachComponent<Immersion>([&](EntityId entity, const Immersion&) {
        const CharacterMovement* movement = reader.TryGet<CharacterMovement>(entity);
        if (movement == nullptr || !ctx.Partitions.Contains(reader.GetEntityPartition(entity))
            || !IsSimulatedHere(reader, entity))
            return;
        if (const LocomotionModeId mode = SwimModeFor(reader, entity); mode != movement->Mode)
            Moving.emplace_back(entity, mode);
    });
    for (const auto& [entity, mode] : Moving)
        (void)RequestLocomotionMode(world, entity, mode, ModeRequestClass::Automatic);
}
