#include "OrbitCameraSystem.h"

#include "PlatformerInputActions.h"

#include <app/GameContexts.h>
#include <camera/CameraSubject.h>
#include <camera/FluidClearance.h>
#include <components/ActiveCameraService.h>
#include <components/CameraComponent.h>
#include <core/logging/Logger.h>
#include <ecs/World.h>
#include <input/InputActionState.h>
#include <math/Quat.h>
#include <participant/LocalControl.h>
#include <physics/PhysicsQueries.h>
#include <runtime/RuntimeFrameLoop.h>
#include <world/RuntimeWorld.h>
#include <world/relocation/Relocation.h>
#include <world/relocation/RelocationSerial.h>
#include <world/relocation/RelocationTurns.h>
#include <world/transform/DerivedTransform.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <span>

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
                    turn = relocation.AimRotation * turn;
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
    if (body != orbit.Followed)
    {
        orbit.Followed = body;
        orbit.FollowedSerial = serial;
        orbit.LastTurn = {};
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
    orbit.FollowedSerial = serial;
}

AimAngles DrawnOrbitAim(const OrbitCameraState& orbit, std::uint32_t drawnSerial)
{
    if (drawnSerial == orbit.FollowedSerial)
        return { orbit.Yaw, orbit.Pitch };
    return { orbit.Yaw - orbit.LastTurn.Yaw, orbit.Pitch - orbit.LastTurn.Pitch };
}

Transform3f OrbitBoom(const Vec3d& pivot, const AimAngles& aim)
{
    return Transform3f{ pivot, Quatf::FromPitchYawRoll(aim.Pitch, aim.Yaw, 0.0f), Vec3d::One() };
}

BoomLean BoomLeanOf(const AimAngles& upright, const Quatf& turnAtCrossing, const PitchLimits& limits)
{
    const Quatf carried = Quatf::FromPitchYawRoll(upright.Pitch, upright.Yaw, 0.0f) * turnAtCrossing;
    const Vec3d pitchYawRoll = carried.ToPitchYawRoll();
    const float pitch = std::clamp(pitchYawRoll.X, limits.Min, limits.Max);
    const float yaw = std::remainder(pitchYawRoll.Y - upright.Yaw, 2.0f * std::numbers::pi_v<float>);
    return { .Aim = { .Yaw = yaw, .Pitch = pitch - upright.Pitch }, .Roll = pitchYawRoll.Z };
}

Transform3f LeanedBoom(const Vec3d& pivot, const AimAngles& upright, const BoomLean& lean, float left,
                       const PitchLimits& limits)
{
    const float pitch = std::clamp(upright.Pitch + lean.Aim.Pitch * left, limits.Min, limits.Max);
    const Quatf rotation = Quatf::FromPitchYawRoll(pitch, upright.Yaw + lean.Aim.Yaw * left, lean.Roll * left);
    return Transform3f{ pivot, rotation, Vec3d::One() };
}

SpringArmReach BoomReach(const Transform3f& boom, float distance, const Vec3d& sightStart)
{
    const Vec3d back = boom.Rotation.RotateVector(Vec3d::Backward());
    const Vec3d along = boom.Position + back * distance - sightStart;
    const float length = along.Magnitude();
    return { .Origin = sightStart,
             .Direction = length > 0.0f ? along / length : back,
             .Length = length,
             .Rotation = boom.Rotation,
             .Shape = CollisionShape::MakeSphere(kEyeRadius),
             .Filter = { .IncludeCharacters = false },
             .Entry = LinkEntry::Sight,
             .ReturnTime = kBoomReturnTime };
}

SpringArmReach OrbitReach(const World& world, const OrbitCameraState& orbit, OrbitRighting& righting, EntityId body,
                          EntityId camera, const CameraEffectClock& now)
{
    // Where the body is drawn this frame, not where it last ticked: a camera
    // that followed the tick pose would step while the body it follows glides.
    const PresentationSample drawn = PresentationSampleOf(world, body, now.Alpha);
    const Vec3d uprightPivot = drawn.Pose.Position + Vec3d{ 0.0f, orbit.PivotHeight, 0.0f };
    const AimAngles aim = DrawnOrbitAim(orbit, drawn.Serial);
    const Transform3f upright = OrbitBoom(uprightPivot, aim);
    righting.View.Update(world,
                         { .Camera = camera,
                           .Rig = body,
                           .Pose = upright,
                           .Serial = drawn.Serial,
                           .TurnDrawnLastFrame = righting.TurnDrawn },
                         RightingSecondsOf(world), now);
    const ViewLean lean = righting.View.LeanFor(camera);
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
    const Transform3f boom = LeanedBoom(uprightPivot + lean.Offset, aim, righting.Read, easing.Left, limits);
    righting.TurnDrawn = upright.Rotation.Conjugate() * boom.Rotation;
    return BoomReach(boom, orbit.Distance, uprightPivot);
}

void OrbitCameraSystem::FrameUpdate(FrameUpdateContext& ctx)
{
    World& world = ctx.Entities;
    OrbitCameraState* orbit = world.TryGetResource<OrbitCameraState>();
    if (orbit == nullptr)
        orbit = &world.AddResource<OrbitCameraState>();

    // The look action on the presentation clock: the orbit turns at the rate
    // frames arrive, and steering reads the yaw it leaves behind.
    if (const InputActionState* actions = world.TryGetResource<InputActionState>())
    {
        if (const PlatformerInputActions* ids = world.TryGetResource<PlatformerInputActions>())
        {
            const Vec2d look = actions->Frame().Axis2(ids->Look);
            orbit->Yaw -= static_cast<float>(look.X);
            orbit->Pitch = std::clamp(orbit->Pitch - static_cast<float>(look.Y),
                                      orbit->MinPitch, orbit->MaxPitch);
        }
    }

    const EntityId subject = LocalControlSubjectOf(world);
    if (subject != Body)
    {
        Body = subject;
        Boom.Reset();
        if (!Camera.IsValid() && Body.IsValid())
        {
            // The game's own camera, in the persistent partition so it outlives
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

    if (!Body.IsValid() || !world.IsAlive(Body) || !Camera.IsValid() || !world.IsAlive(Camera)
        || Physics == nullptr)
        return;
    LocalTransform* transform = world.TryGet<LocalTransform>(Camera);
    if (transform == nullptr)
        return;

    FollowRelocations(*orbit, world, Body);
    const CameraEffectClock now = CameraEffectClock::At(ctx.Runtime.GetSimulationClock(), ctx.Presentation.Alpha);
    // The engine's presentation runs a righting for this camera too; with no parent it never leans there.
    SpringArmReach boom = OrbitReach(world, *orbit, Righting, Body, Camera, now);
    boom.Filter.IgnoreEntities = std::span(&Body, 1);
    const PhysicsQueries queries(*Physics);
    const SpringArmEnd eye =
        Boom.Extend(queries, ActiveLinksOf(world), LocalCollision, boom, static_cast<float>(ctx.WallDeltaSeconds));
    transform->Value.Position = eye.Position;
    transform->Value.Rotation = eye.Rotation;
    KeepEyeClearOfFluid(world, queries, Camera, eye.Position, boom.Origin);
}
