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
    // Pitch is read towards where the upright boom looks, so a lean past straight up reads as more pitch.
    const Vec3d right = boom.Rotation.RotateVector(Vec3d::Right());
    const Vec3d ahead = Vec3d::Up().Cross(right);
    const Vec3d looking = leaned.Rotation.RotateVector(Vec3d::Forward());
    const float pitch = std::atan2(looking.Dot(Vec3d::Up()), looking.Dot(ahead));
    const float pastLimit = pitch - std::clamp(pitch, limits.Min, limits.Max);
    const Quatf pitchedBack = Quatf::FromAxisAngle(right, -pastLimit);
    return Transform3f{ leaned.Position, (pitchedBack * leaned.Rotation).Normalized(), Vec3d::One() };
}

Transform3f BoomCameraPose(const Transform3f& boom, float distance, std::span<const ResolvedLink> links,
                           const Vec3d& sightFrom)
{
    const Vec3d end = boom.Position + boom.Rotation.RotateVector(Vec3d::Backward()) * distance;
    // The boom is a line of sight, so it passes either aperture whichever way the link lets travellers go.
    const std::optional<LinkContinuation> through = ContinueThroughLinks(links, sightFrom, end, LinkEntry::Sight);
    if (!through)
        return Transform3f{ end, boom.Rotation, Vec3d::One() };
    return Transform3f{ through->End, through->Mapping.Rotation * boom.Rotation, Vec3d::One() };
}

Transform3f OrbitCameraPose(const Vec3d& pivot, const AimAngles& aim, float distance,
                            std::span<const ResolvedLink> links)
{
    return BoomCameraPose(OrbitBoom(pivot, aim), distance, links, pivot);
}

OrbitPlacement PlaceOrbitCamera(const World& world, const OrbitCameraState& orbit, ViewRighting& righting,
                                EntityId body, EntityId camera, const CameraEffectClock& now)
{
    // Where the body is drawn this frame, not where it last ticked: a camera
    // that followed the tick pose would step while the body it follows glides.
    const PresentationSample drawn = PresentationSampleOf(world, body, now.Alpha);
    const Vec3d pivot = drawn.Pose.Position + Vec3d{ 0.0f, orbit.PivotHeight, 0.0f };
    const AimAngles aim = DrawnOrbitAim(orbit, drawn.Serial);
    const Transform3f upright = OrbitBoom(pivot, aim);
    righting.Update(world, { .Camera = camera, .Rig = body, .Pose = upright, .Serial = drawn.Serial },
                    RightingSecondsOf(world), now);
    const ViewLean lean = righting.LeanFor(camera);
    const std::span<const ResolvedLink> links = ActiveLinksOf(world);
    if (lean.IsSettled())
        return { OrbitCameraPose(pivot, aim, orbit.Distance, links), pivot };
    // The line of sight starts at the upright pivot: the pivot the link carried may still be behind the exit.
    const Transform3f leaned = LeanedBoom(upright, lean, { orbit.MinPitch, orbit.MaxPitch });
    return { BoomCameraPose(leaned, orbit.Distance, links, pivot), pivot };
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
    const OrbitPlacement placed = PlaceOrbitCamera(world, *orbit, Righting, Body, Camera, now);
    transform->Value.Position = placed.Camera.Position;
    transform->Value.Rotation = placed.Camera.Rotation;
    if (Physics != nullptr)
        KeepEyeClearOfFluid(world, PhysicsQueries(*Physics), Camera, placed.Camera.Position, placed.Pivot);
}
