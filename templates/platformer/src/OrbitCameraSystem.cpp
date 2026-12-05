#include "OrbitCameraSystem.h"

#include "PlatformerInputActions.h"

#include <app/GameContexts.h>
#include <camera/CameraSubject.h>
#include <components/ActiveCameraService.h>
#include <components/CameraComponent.h>
#include <core/logging/Logger.h>
#include <ecs/World.h>
#include <input/InputActionState.h>
#include <math/Quat.h>
#include <math/geometry/3d/RigidMapping.h>
#include <participant/LocalControl.h>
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
    // The turn about world up of the frame's relocations of `body` after `from`, up to `to`.
    float RecordedTurn(const World& world, EntityId body, std::uint32_t from, std::uint32_t to)
    {
        const RelocationTurns* ring = world.IsRegistered<RelocationTurns>() ? world.TryGet<RelocationTurns>(body)
                                                                            : nullptr;
        if (ring != nullptr)
            if (const std::optional<float> turn = TurnBetween(*ring, from, to))
                return *turn;
        float turn = 0.0f;
        if (const FrameRelocations* frame = world.TryGetResource<FrameRelocations>())
            for (const FrameRelocation& relocation : frame->All())
                if (relocation.Entity == body && SerialBefore(from, relocation.Serial)
                    && !SerialBefore(to, relocation.Serial))
                    turn += YawAboutWorldUp(relocation.Mapping.Rotation);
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
        orbit.LastTurn = 0.0f;
        return;
    }
    if (serial == orbit.FollowedSerial)
        return;
    // A correction that took back the last relocation takes back its turn.
    const float turn = SerialBefore(serial, orbit.FollowedSerial)
        ? -orbit.LastTurn
        : RecordedTurn(world, body, orbit.FollowedSerial, serial);
    orbit.Yaw += turn;
    orbit.LastTurn = turn;
    orbit.FollowedSerial = serial;
}

float DrawnOrbitYaw(const OrbitCameraState& orbit, std::uint32_t drawnSerial)
{
    return drawnSerial == orbit.FollowedSerial ? orbit.Yaw : orbit.Yaw - orbit.LastTurn;
}

Transform3f OrbitCameraPose(const Vec3d& pivot, float yaw, float pitch, float distance,
                            std::span<const ResolvedLink> links)
{
    const Quatf rotation = Quatf::FromAxisAngle(Vec3d::Up(), yaw) * Quatf::FromAxisAngle(Vec3d::Right(), pitch);
    const Vec3d end = pivot + rotation.RotateVector(Vec3d::Backward()) * distance;
    // The boom is a line of sight, so it passes either aperture whichever way the link lets travellers go.
    const std::optional<LinkContinuation> through = ContinueThroughLinks(links, pivot, end, LinkEntry::Sight);
    if (!through)
        return Transform3f{ end, rotation, Vec3d::One() };
    const Transform3f& mapping = through->Entered == DockSide::A ? through->Link->AToB : through->Link->BToA;
    return Transform3f{ through->End, mapping.Rotation * rotation, Vec3d::One() };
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
            Log->Info("PlatformerGame: orbit camera following the player's body");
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
    const ResolvedLinks* links = world.TryGetResource<ResolvedLinks>();
    const Transform3f pose = OrbitCameraPose(pivot, DrawnOrbitYaw(*orbit, drawn.Serial), orbit->Pitch,
                                             orbit->Distance,
                                             links != nullptr ? links->Active() : std::span<const ResolvedLink>{});
    transform->Value.Position = pose.Position;
    transform->Value.Rotation = pose.Rotation;
}
