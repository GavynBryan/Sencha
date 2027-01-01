#include <pawn/FirstPersonCameraSystem.h>

#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <camera/CameraExclusion.h>
#include <camera/CameraSubject.h>
#include <camera/FluidClearance.h>
#include <components/ActiveCameraService.h>
#include <components/CameraComponent.h>
#include <controller/LocalLookFollowSystem.h>
#include <controller/LookOrientation.h>
#include <core/logging/Logger.h>
#include <ecs/World.h>
#include <movement/CrouchStep.h>
#include <movement/components/CharacterCrouch.h>
#include <participant/LocalControl.h>
#include <pawn/PawnKit.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsStepSystem.h>
#include <seat/SeatRelations.h>
#include <seat/SeatsThroughLinks.h>
#include <world/relocation/RelocationSerial.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/PresentationPose.h>

#include <algorithm>
#include <cmath>

namespace
{
// The camera a body carries: a child with a CameraComponent. One per pawn is
// the authoring rule; a prefab with several gets the first.
EntityId CameraChildOf(const World& world, EntityId body)
{
    if (!world.IsRegistered<CameraComponent>() || !world.IsRegistered<Parent>())
        return EntityId{};

    for (const EntityId entity : world.GetAliveEntities())
    {
        const Parent* parent = world.TryGet<Parent>(entity);
        if (parent != nullptr && parent->Entity == body && world.HasComponent<CameraComponent>(entity))
            return entity;
    }
    return EntityId{};
}

// Looking out from inside the body: the body is not in the picture.
void ExcludeBody(World& world, EntityId camera, EntityId body)
{
    if (!world.IsRegistered<CameraExclusion>())
        return;
    if (CameraExclusion* exclusion = world.TryGet<CameraExclusion>(camera))
        exclusion->Excluded = body;
    else
        world.AddComponent<CameraExclusion>(camera, CameraExclusion{ body });
}

// Whether it is still drawn on the side of a link it has already left, which it is for part of a tick.
bool IsDrawnBeforeItsCrossing(const World& world, EntityId entity, double alpha)
{
    return entity.IsValid()
        && PlacedSampleOf(world, entity, alpha).Serial != RelocationSerialOf(world, PresentationRootOf(world, entity));
}

// The look turned through a link on its tick, but the picture has not gone over
// yet. On foot that matters only for a crossing that tilts the body; seated, the
// lean is read across the body and what it sits in, so any crossing of either.
bool IsHeldAtCrossing(const World& world, EntityId body, double alpha)
{
    const EntityId seat = SeatOf(world, body);
    if (!seat.IsValid())
        return IsDrawnBeforeTiltingCrossing(world, body, alpha);
    return IsDrawnBeforeItsCrossing(world, body, alpha) || IsDrawnBeforeItsCrossing(world, seat, alpha);
}

// How far what `body` sits in has leant from `bodysUp`, the way up of the body where it is, all as drawn now.
Quatf DrawnLean(const World& world, EntityId body, const Vec3d& bodysUp, double alpha)
{
    const EntityId seat = SeatOf(world, body);
    if (!seat.IsValid())
        return Quatf::Identity();
    const Quatf drawn =
        VehicleSpaceToOccupant(world, body).Rotation * PlacedPoseOf(world, seat, alpha).Rotation;
    const Vec3d up = drawn.RotateVector(Vec3d::Up());
    const Vec3d axis = bodysUp.Cross(up);
    const float across = axis.Magnitude();
    return across > 0.0001f ? Quatf::FromAxisAngle(axis * (1.0f / across), std::atan2(across, bodysUp.Dot(up)))
                            : Quatf::Identity();
}
} // namespace

// The look follow is required: without it the body never takes this
// machine's look, and the camera would hang still with no word why.
void FirstPersonCameraSystem::Order(SystemOrder& order)
{
    order.After<LocalLookFollowSystem>();
    order.AfterIfPresent<PawnSettlementSystem>();
}

void FirstPersonCameraSystem::FrameUpdate(FrameUpdateContext& ctx)
{
    World& world = ctx.Entities;
    const EntityId subject = LocalControlSubjectOf(world);
    if (subject != Body)
        Attach(world, subject);

    if (!Camera.IsValid() || !world.IsAlive(Camera) || !world.IsAlive(Body))
        return;
    const LookOrientation* look = world.TryGet<LookOrientation>(Body);
    if (look == nullptr || !world.HasComponent<LocalTransform>(Camera))
        return;

    // The camera keeps the pose it went in with until the picture crosses.
    const double alpha = ctx.Presentation.Alpha;
    if (IsHeldAtCrossing(world, Body, alpha))
        return;

    Place(world, DrawnPitch(world, *look, ctx), alpha);
    if (Physics != nullptr)
    {
        const Vec3d eye = PlacedPoseOf(world, Camera, alpha).Position;
        KeepEyeClearOfFluid(world, PhysicsQueries(*Physics), Camera, eye, eye);
    }
}

void FirstPersonCameraSystem::Attach(World& world, EntityId subject)
{
    Body = subject;
    Camera = subject.IsValid() ? CameraChildOf(world, subject) : EntityId{};
    world.GetResource<ActiveCameraService>().SetActive(Camera);
    if (Camera.IsValid())
    {
        ExcludeBody(world, Camera, Body);
        // Effects for this body's player -- a landing, a recoil -- reach this view only.
        SetCameraSubject(world, Camera, Body);
        if (Log != nullptr)
            Log->Info("local player attached to its pawn");
    }
    else if (subject.IsValid() && Log != nullptr)
    {
        Log->Warn("the driven body carries no camera child; nothing is looking through it");
    }
}

// The body's pitch plus whatever this machine's look input has gathered since
// the last tick, so the view tracks the pointer at the rate frames arrive
// rather than the rate ticks run.
float FirstPersonCameraSystem::DrawnPitch(const World& world, const LookOrientation& look,
                                          const FrameUpdateContext& ctx) const
{
    const PendingLookInput* pending = world.TryGetResource<PendingLookInput>();
    if (pending == nullptr || !world.IsRegistered<LocalLookControl>() || !world.HasComponent<LocalLookControl>(Body))
        return look.Pitch;
    const float rateTime = static_cast<float>(ctx.Presentation.Alpha * ctx.Presentation.DeltaSeconds);
    return std::clamp(look.Pitch + pending->Pitch + pending->RatePitch * rateTime, look.MinPitch, look.MaxPitch);
}

// Yaw and position come through the hierarchy from the body. A seat's lean
// tips the view with it, and a crouch lowers the eye.
void FirstPersonCameraSystem::Place(World& world, float pitch, double alpha) const
{
    LocalTransform& transform = *world.TryGet<LocalTransform>(Camera);
    const Quatf facing = PlacedPoseOf(world, Body, alpha).Rotation;
    const Quatf lean = facing.Inverse() * DrawnLean(world, Body, facing.RotateVector(Vec3d::Up()), alpha) * facing;
    transform.Value.Rotation = lean * Quatf::FromAxisAngle(Vec3d::Right(), pitch);
    if (const CharacterCrouch* crouch = std::as_const(world).TryGetIfRegistered<CharacterCrouch>(Body))
        transform.Value.Position = lean.RotateVector(Vec3d(0.0f, DrawnEyeOffset(*crouch, alpha), 0.0f));
}

FirstPersonCameraSystem& RegisterFirstPersonCamera(EngineSchedule& schedule, Logger& log)
{
    FirstPersonCameraSystem& camera = schedule.Register<FirstPersonCameraSystem>();
    camera.Log = &log;
    if (const PhysicsStepSystem* physics = schedule.Get<PhysicsStepSystem>())
        camera.Physics = &physics->GetSimulation();
    return camera;
}
