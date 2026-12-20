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
#include <world/RuntimeWorld.h>
#include <world/relocation/Relocation.h>
#include <world/relocation/RelocationSerial.h>
#include <world/relocation/RelocationTurns.h>
#include <world/transform/DerivedTransform.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>

#include <algorithm>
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

Transform3f OrbitCameraPose(const Vec3d& pivot, const AimAngles& aim, float distance,
                            std::span<const ResolvedLink> links)
{
    const Quatf rotation = Quatf::FromAxisAngle(Vec3d::Up(), aim.Yaw) * Quatf::FromAxisAngle(Vec3d::Right(), aim.Pitch);
    const Vec3d end = pivot + rotation.RotateVector(Vec3d::Backward()) * distance;
    // The boom is a line of sight, so it passes either aperture whichever way the link lets travellers go.
    const std::optional<LinkContinuation> through = ContinueThroughLinks(links, pivot, end, LinkEntry::Sight);
    if (!through)
        return Transform3f{ end, rotation, Vec3d::One() };
    return Transform3f{ through->End, through->Mapping.Rotation * rotation, Vec3d::One() };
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
    // Where the body is drawn this frame, not where it last ticked: a camera
    // that followed the tick pose would step while the body it follows glides.
    const PresentationSample drawn = PresentationSampleOf(world, Body, ctx.Presentation.Alpha);
    const Vec3d pivot = drawn.Pose.Position + Vec3d{ 0.0f, orbit->PivotHeight, 0.0f };
    const Transform3f pose = OrbitCameraPose(pivot, DrawnOrbitAim(*orbit, drawn.Serial), orbit->Distance,
                                             ActiveLinksOf(world));
    transform->Value.Position = pose.Position;
    transform->Value.Rotation = pose.Rotation;
    if (Physics != nullptr)
        KeepEyeClearOfFluid(world, PhysicsQueries(*Physics), Camera, pose.Position, pivot);
}
