#include <pawn/OrbitSteeringSystem.h>

#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <input/InputActionResolveSystem.h>
#include <movement/MovementRegistration.h>
#include <ecs/Query.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <input/InputActionSource.h>
#include <input/InputActionState.h>
#include <math/Quat.h>
#include <movement/MovementIntent.h>
#include <movement/MovementTags.h>
#include <net/PawnCommandCapture.h>
#include <net/PeerCommandRuntime.h>
#include <participant/LocalControl.h>
#include <pawn/MovementInputBinding.h>
#include <pawn/OrbitCameraSystem.h>
#include <pawn/PawnSteeringSystem.h>
#include <world/transform/TransformComponents.h>

#include <cmath>
#include <cstdint>

AimAngles SteeringAimOf(const OrbitCameraState& orbit)
{
    return { .Yaw = orbit.Yaw, .Pitch = orbit.Pitch - kOrbitRestPitch };
}

float FacingYawFor(const Vec3d& wish, float current)
{
    if (wish.SqrMagnitude() < 1e-6f)
        return current;
    // Forward is -Z in this engine's frame, so a wish along it is yaw zero.
    return std::atan2(-wish.X, -wish.Z);
}

void OrbitSteeringSystem::Order(SystemOrder& order)
{
    // On the tick record, in the camera's frame, which the orbit system wrote last frame.
    order.After<InputActionResolveSystem>();
    OrderBeforeMovement(order);
    order.AfterIfPresent<PeerCommandFeedSystem>();
    order.BeforeIfPresent<PawnCommandCaptureSystem>();
}

void OrbitSteeringSystem::FixedLogic(FixedLogicContext& ctx)
{
    World& world = ctx.Entities;
    if (!world.IsRegistered<MovementIntent>() || !world.IsRegistered<GameplayTagContainer>()
        || !world.IsRegistered<LocalTransform>())
    {
        return;
    }
    const MovementTags* tags = world.TryGetResource<MovementTags>();
    const MovementInputBinding* binding = world.TryGetResource<MovementInputBinding>();
    OrbitCameraState* orbit = world.TryGetResource<OrbitCameraState>();
    if (tags == nullptr || orbit == nullptr)
        return;

    // A body that crossed a link last tick has its orbit turned before this tick's
    // wish is taken from it, whether or not a frame was drawn in between.
    FollowRelocations(*orbit, world, LocalControlSubjectOf(world));
    const InputActionSources sources(world);
    const AimAngles aim = SteeringAimOf(*orbit);

    // Cached across ticks: constructing a query scans the archetypes.
    if (!Steer)
        Steer.emplace(world);
    Steer->ForEachChunkIn(ctx.Partitions, [&](auto& view)
    {
        auto intents = view.template Write<MovementIntent>();
        auto transforms = view.template Write<LocalTransform>();
        const auto entityTags = view.template Read<GameplayTagContainer>();
        for (std::uint32_t index = 0; index < view.Count(); ++index)
        {
            if (!entityTags[index].HasExact(tags->Controlled))
                continue;
            if (binding == nullptr)
            {
                Unbound.Say("OrbitSteeringSystem");
                return;
            }
            const EntityId steered = view.Entity(index);
            SteerFromActions(intents[index], aim, sources.TickFor(steered), *binding, IsSwimming(world, steered));

            // The body faces where it runs. Its current yaw is read back from
            // its own rotation, so a body left alone keeps facing where it
            // stopped.
            const Vec3d facing =
                transforms[index].Value.Rotation.RotateVector(Vec3d::Forward());
            const float current = std::atan2(-facing.X, -facing.Z);
            transforms[index].Value.Rotation =
                Quatf::FromAxisAngle(Vec3d::Up(), FacingYawFor(intents[index].WishDir, current));
        }
    });
}

OrbitSteeringSystem& RegisterOrbitSteering(EngineSchedule& schedule, Logger& log)
{
    OrbitSteeringSystem& steering = schedule.Register<OrbitSteeringSystem>();
    steering.Unbound.Log = &log;
    return steering;
}
