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

namespace
{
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

    // Rounding never picks the side of an exact half turn: it reads as the one above `reference`.
    constexpr float kHalfTurnSlack = 1.0e-3f;

    // The pitch of `looking` off level, towards `ahead`: straight behind and level reads as half a turn.
    float PitchTowards(const Vec3d& looking, const Vec3d& ahead)
    {
        return std::atan2(looking.Dot(Vec3d::Up()), looking.Dot(ahead));
    }

    // How far `turn` pitches a view, as its twist about the view's own right axis, by the way round it eases to none.
    float PitchTwistOf(const Quatf& turn)
    {
        const float sameWayRound = turn.W < 0.0f ? -1.0f : 1.0f;
        return 2.0f * std::atan2(sameWayRound * turn.X, sameWayRound * turn.W);
    }

    // `angle` as the one within half a turn of `reference`.
    float AsAngleNear(float angle, float reference)
    {
        const float turn = angle - reference;
        return reference + std::remainder(turn - kHalfTurnSlack, 2.0f * std::numbers::pi_v<float>) + kHalfTurnSlack;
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

Transform3f LeanedBoom(const Transform3f& boom, const ViewLean& lean, const PitchLimits& limits)
{
    const Transform3f leaned = LeanedPose(boom, lean);
    // Right is level because the upright boom has no roll; pitch is read towards where it looks, so a
    // lean past straight up reads as more pitch.
    const Vec3d right = boom.Rotation.RotateVector(Vec3d::Right());
    const Vec3d ahead = Vec3d::Up().Cross(right);
    const float uprightPitch = PitchTowards(boom.Rotation.RotateVector(Vec3d::Forward()), ahead);
    const float leanedPitch = PitchTowards(leaned.Rotation.RotateVector(Vec3d::Forward()), ahead);
    // Read near the lean's own pitch, so the reading follows the lean round past half a turn instead of wrapping.
    const float pitch = AsAngleNear(leanedPitch, uprightPitch + PitchTwistOf(lean.Turn));
    const float pastLimit = pitch - std::clamp(pitch, limits.Min, limits.Max);
    const Quatf pitchedBack = Quatf::FromAxisAngle(right, -pastLimit);
    return Transform3f{ leaned.Position, (pitchedBack * leaned.Rotation).Normalized(), Vec3d::One() };
}

Transform3f BoomCameraPose(const Transform3f& boom, float distance, std::span<const ResolvedLink> links,
                           const Vec3d& sightStart)
{
    const Vec3d end = boom.Position + boom.Rotation.RotateVector(Vec3d::Backward()) * distance;
    // The boom is a line of sight, so it passes either aperture whichever way the link lets travellers go.
    const std::optional<LinkContinuation> through = ContinueThroughLinks(links, sightStart, end, LinkEntry::Sight);
    if (!through)
        return Transform3f{ end, boom.Rotation, Vec3d::One() };
    return Transform3f{ through->End, through->Mapping.Rotation * boom.Rotation, Vec3d::One() };
}

OrbitPlacement PlaceOrbitCamera(const World& world, const OrbitCameraState& orbit, ViewRighting& righting,
                                EntityId body, EntityId camera, const CameraEffectClock& now)
{
    // Where the body is drawn this frame, not where it last ticked: a camera
    // that followed the tick pose would step while the body it follows glides.
    const PresentationSample drawn = PresentationSampleOf(world, body, now.Alpha);
    const Vec3d uprightPivot = drawn.Pose.Position + Vec3d{ 0.0f, orbit.PivotHeight, 0.0f };
    const Transform3f upright = OrbitBoom(uprightPivot, DrawnOrbitAim(orbit, drawn.Serial));
    righting.Update(world, { .Camera = camera, .Rig = body, .Pose = upright, .Serial = drawn.Serial },
                    RightingSecondsOf(world), now);
    const ViewLean lean = righting.LeanFor(camera);
    const Transform3f boom = lean.IsSettled() ? upright : LeanedBoom(upright, lean, { orbit.MinPitch, orbit.MaxPitch });
    return { BoomCameraPose(boom, orbit.Distance, ActiveLinksOf(world), uprightPivot), uprightPivot };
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

    if (!Body.IsValid() || !world.IsAlive(Body) || !Camera.IsValid() || !world.IsAlive(Camera))
        return;
    LocalTransform* transform = world.TryGet<LocalTransform>(Camera);
    if (transform == nullptr)
        return;

    FollowRelocations(*orbit, world, Body);
    const CameraEffectClock now = CameraEffectClock::At(ctx.Runtime.GetSimulationClock(), ctx.Presentation.Alpha);
    // The engine's presentation runs a righting for this camera too; with no parent it never leans there.
    const OrbitPlacement placed = PlaceOrbitCamera(world, *orbit, Righting, Body, Camera, now);
    transform->Value.Position = placed.Camera.Position;
    transform->Value.Rotation = placed.Camera.Rotation;
    if (Physics != nullptr)
        KeepEyeClearOfFluid(world, PhysicsQueries(*Physics), Camera, placed.Camera.Position, placed.UprightPivot);
}
