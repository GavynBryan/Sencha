#include <pawn/OrbitCameraSystem.h>

#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <camera/CameraSubject.h>
#include <camera/FluidClearance.h>
#include <components/ActiveCameraService.h>
#include <components/CameraComponent.h>
#include <controller/LocalLookFollowSystem.h>
#include <controller/LookOrientation.h>
#include <core/logging/Logger.h>
#include <ecs/World.h>
#include <input/InputActionState.h>
#include <math/Quat.h>
#include <participant/LocalControl.h>
#include <pawn/PawnKit.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsStepSystem.h>
#include <runtime/RuntimeFrameLoop.h>
#include <world/GravityFrame.h>
#include <world/RuntimeWorld.h>
#include <world/relocation/Relocation.h>
#include <world/relocation/RelocationSerial.h>
#include <world/relocation/RelocationTurns.h>
#include <world/transform/DerivedTransform.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/PresentationPose.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace
{
    // Keeps the near plane out of the wall the boom stops at.
    constexpr float kEyeRadius = 0.2f;
    constexpr float kBoomReturnTime = 0.15f;

    // What turned an aim in the relocations of `body` after `from`, up to `to`.
    Quatf RecordedAimTurn(const World& world, EntityId body, std::uint32_t from, std::uint32_t to)
    {
        const RelocationTurns* ring = world.IsRegistered<RelocationTurns>() ? world.TryGet<RelocationTurns>(body)
                                                                            : nullptr;
        if (ring != nullptr)
            if (const std::optional<Quatf> turn = AimTurnBetween(*ring, from, to))
                return *turn;
        Quatf turn = Quatf::Identity();
        if (const FrameRelocations* frame = world.TryGetResource<FrameRelocations>())
            for (const FrameRelocation& relocation : frame->All())
                if (relocation.Entity == body && SerialBefore(from, relocation.Serial)
                    && !SerialBefore(to, relocation.Serial))
                    turn = relocation.AimTurnInFrame * turn;
        return turn;
    }

    // The player's setting, which every righted view follows.
    float RightingSecondsOf(const World& world)
    {
        const CameraRightingState* righting = world.TryGetResource<CameraRightingState>();
        return righting != nullptr ? righting->Settings.Seconds : 0.0f;
    }
}

void FollowRelocations(OrbitCameraState& orbit, const World& world, EntityId body)
{
    const std::uint32_t serial = RelocationSerialOf(world, body);
    const GravityFrame frameBefore = orbit.FrameLastFollowed;
    orbit.FrameLastFollowed = GravityFrameOf(world, body);
    if (body != orbit.Followed)
    {
        orbit.Followed = body;
        orbit.FollowedSerial = serial;
        orbit.LastTurn = {};
        orbit.FrameBeforeLastRelocation = orbit.FrameLastFollowed;
        return;
    }
    if (serial == orbit.FollowedSerial)
        return;
    // A correction that took back the last relocation takes back its turn.
    const AimAngles before{ orbit.Yaw, orbit.Pitch };
    const AimAngles after = SerialBefore(serial, orbit.FollowedSerial)
        ? AimAngles{ orbit.Yaw - orbit.LastTurn.Yaw, orbit.Pitch - orbit.LastTurn.Pitch }
        : TurnAim(before, RecordedAimTurn(world, body, orbit.FollowedSerial, serial), { orbit.MinPitch, orbit.MaxPitch }).Aim;
    orbit.Yaw = after.Yaw;
    orbit.Pitch = after.Pitch;
    orbit.LastTurn = { after.Yaw - before.Yaw, after.Pitch - before.Pitch };
    orbit.FrameBeforeLastRelocation = frameBefore;
    orbit.FollowedSerial = serial;
}

AimAngles DrawnOrbitAim(const OrbitCameraState& orbit, std::uint32_t drawnSerial)
{
    if (drawnSerial == orbit.FollowedSerial)
        return { orbit.Yaw, orbit.Pitch };
    return { orbit.Yaw - orbit.LastTurn.Yaw, orbit.Pitch - orbit.LastTurn.Pitch };
}

GravityFrame DrawnOrbitFrame(const OrbitCameraState& orbit, const World& world, EntityId body,
                             std::uint32_t drawnSerial)
{
    return drawnSerial == orbit.FollowedSerial ? GravityFrameOf(world, body) : orbit.FrameBeforeLastRelocation;
}

Transform3f OrbitBoom(const GravityFrame& frame, const Vec3d& pivot, const AimAngles& aim)
{
    const Quatf rotationInFrame = Quatf::FromPitchYawRoll(aim.Pitch, aim.Yaw, 0.0f);
    return Transform3f{ pivot, FrameToWorld(frame, rotationInFrame), Vec3d::One() };
}

BoomLean BoomLeanOf(const AimAngles& upright, const Quatf& turnAtCrossing, const PitchLimits& limits)
{
    const Quatf carried = Quatf::FromPitchYawRoll(upright.Pitch, upright.Yaw, 0.0f) * turnAtCrossing;
    const Vec3d pitchYawRoll = carried.ToPitchYawRoll();
    const float pitch = std::clamp(pitchYawRoll.X, limits.Min, limits.Max);
    const float yaw = std::remainder(pitchYawRoll.Y - upright.Yaw, 2.0f * std::numbers::pi_v<float>);
    return { .Aim = { .Yaw = yaw, .Pitch = pitch - upright.Pitch }, .Roll = pitchYawRoll.Z };
}

Transform3f LeanedBoom(const GravityFrame& frame, const Vec3d& pivot, const AimAngles& upright, const BoomLean& lean,
                       float left, const PitchLimits& limits)
{
    const float pitch = std::clamp(upright.Pitch + lean.Aim.Pitch * left, limits.Min, limits.Max);
    const Quatf rotationInFrame = Quatf::FromPitchYawRoll(pitch, upright.Yaw + lean.Aim.Yaw * left, lean.Roll * left);
    return Transform3f{ pivot, FrameToWorld(frame, rotationInFrame), Vec3d::One() };
}

SpringArmReach BoomReach(const Transform3f& boom, float distance, const Vec3d& sightStart)
{
    const Vec3d backward = boom.Rotation.RotateVector(Vec3d::Backward());
    const Vec3d eye = boom.Position + backward * distance;
    const Vec3d toEye = eye - sightStart;
    const float length = toEye.Magnitude();
    return { .Origin = sightStart,
             .Direction = length > 0.0f ? toEye / length : backward,
             .Length = length,
             .Rotation = boom.Rotation,
             .Shape = CollisionShape::MakeSphere(kEyeRadius),
             .Filter = { .IncludeCharacters = false },
             .Entry = LinkEntry::Sight,
             .ReturnTime = kBoomReturnTime };
}

SpringArmReach OrbitReach(const World& world, const OrbitCameraState& orbit, OrbitRighting& righting, EntityId body,
                          EntityId camera, const PresentationClock& now)
{
    // Where the body is drawn this frame, not where it last ticked: a camera
    // that followed the tick pose would step while the body it follows glides.
    const PresentationSample drawn = PlacedSampleOf(world, body, now.Alpha);
    const GravityFrame frame = DrawnOrbitFrame(orbit, world, body, drawn.Serial);
    const Vec3d uprightPivot = drawn.Pose.Position + FrameToWorld(frame, Vec3d{ 0.0f, orbit.PivotHeight, 0.0f });
    const AimAngles aim = DrawnOrbitAim(orbit, drawn.Serial);
    const Transform3f upright = OrbitBoom(frame, uprightPivot, aim);
    righting.View.Update(world,
                         { .Camera = camera,
                           .Rig = body,
                           .Pose = upright,
                           .Serial = drawn.Serial,
                           .TurnDrawnLastFrame = righting.TurnDrawn },
                         RightingSecondsOf(world), now);
    const PoseLean lean = righting.View.LeanFor(camera);
    if (lean.IsSettled())
    {
        righting.TurnDrawn = Quatf::Identity();
        return BoomReach(upright, orbit.Distance, uprightPivot);
    }
    const PitchLimits limits{ orbit.MinPitch, orbit.MaxPitch };
    const ViewRighting::LeanBeingEased easing = righting.View.EasingFor(camera);
    if (easing.AtCrossing.Turn != righting.TurnRead)
    {
        righting.Read = BoomLeanOf(aim, easing.AtCrossing.Turn, limits);
        righting.TurnRead = easing.AtCrossing.Turn;
    }
    const Transform3f boom =
        LeanedBoom(frame, uprightPivot + lean.Offset, aim, righting.Read, easing.Left, limits);
    righting.TurnDrawn = upright.Rotation.Conjugate() * boom.Rotation;
    return BoomReach(boom, orbit.Distance, uprightPivot);
}

void OrbitCameraSystem::Order(SystemOrder& order)
{
    order.AfterIfPresent<PawnSettlementSystem, LocalLookFollowSystem>();
}

void OrbitCameraSystem::FrameUpdate(FrameUpdateContext& ctx)
{
    if (Physics == nullptr)
        return;
    World& world = ctx.Entities;
    OrbitCameraState* orbit = world.TryGetResource<OrbitCameraState>();
    if (orbit == nullptr)
        orbit = &world.AddResource<OrbitCameraState>();
    TurnOrbit(world, *orbit);

    const EntityId subject = LocalControlSubjectOf(world);
    if (subject != Body)
        Follow(world, subject);

    if (!Body.IsValid() || !world.IsAlive(Body) || !Camera.IsValid() || !world.IsAlive(Camera))
        return;
    LocalTransform* transform = world.TryGet<LocalTransform>(Camera);
    if (transform == nullptr)
        return;

    FollowRelocations(*orbit, world, Body);
    const PresentationClock now = PresentationClock::At(ctx.Runtime.GetSimulationClock(), ctx.Presentation.Alpha);
    // The engine's presentation runs a righting for this camera too; with no parent it never leans there.
    const SpringArmReach reach = OrbitReach(world, *orbit, Righting, Body, Camera, now);
    const PhysicsQueries queries(*Physics);
    const SpringArmEnd eye =
        Arm.Extend(queries, ActiveLinksOf(world), LocalCollision, reach, static_cast<float>(ctx.WallDeltaSeconds));
    transform->Value.Position = eye.Position;
    transform->Value.Rotation = eye.Rotation;
    KeepEyeClearOfFluid(world, queries, Camera, eye.Position, reach.Origin);
}

// The look action on the presentation clock: the orbit turns at the rate
// frames arrive, and steering reads the yaw it leaves behind.
void OrbitCameraSystem::TurnOrbit(const World& world, OrbitCameraState& orbit)
{
    const InputActionState* actions = world.TryGetResource<InputActionState>();
    const LookInputBinding* binding = world.TryGetResource<LookInputBinding>();
    if (actions == nullptr || binding == nullptr)
        return;
    const Vec2d look = actions->Frame().Axis2(binding->Look);
    orbit.Yaw -= static_cast<float>(look.X);
    orbit.Pitch = std::clamp(orbit.Pitch - static_cast<float>(look.Y), orbit.MinPitch, orbit.MaxPitch);
}

void OrbitCameraSystem::Follow(World& world, EntityId subject)
{
    Body = subject;
    Arm.Reset();
    if (!Camera.IsValid() && Body.IsValid())
    {
        // The kit's own camera, in the persistent partition so it outlives
        // whatever level the body is standing in.
        Camera = world.CreateEntity(PersistentStoragePartition);
        world.AddComponent<LocalTransform>(Camera, LocalTransform{});
        SeedDerivedWorldTransform(world, Camera);
        world.AddComponent<CameraComponent>(Camera, CameraComponent{});
    }
    world.GetResource<ActiveCameraService>().SetActive(Body.IsValid() ? Camera : EntityId{});
    // The boom presents the body's view, though it sits outside it.
    SetCameraSubject(world, Camera, Body);
    if (Body.IsValid() && Log != nullptr)
        Log->Info("orbit camera following the player's body");
}

OrbitCameraSystem& RegisterOrbitCamera(EngineSchedule& schedule, Logger& log)
{
    OrbitCameraSystem& camera = schedule.Register<OrbitCameraSystem>();
    camera.Log = &log;
    if (PhysicsStepSystem* physics = schedule.Get<PhysicsStepSystem>())
    {
        camera.Physics = &physics->GetSimulation();
        camera.LocalCollision = physics->GetCharacterMovers().LocalCollision();
    }
    return camera;
}
