#pragma once

#include "../support/TurnedUps.h"
#include "AuthoredJointScene.h"
#include "VerbRefused.h"

#include <carry/BodyCarry.h>
#include <carry/BodyCarrySystem.h>
#include <carry/CarryHold.h>
#include <carry/CarryVerbs.h>
#include <controller/Aim.h>
#include <controller/AimOrigin.h>
#include <controller/LookOrientation.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/MotionChannels.h>
#include <physics/CharacterControllerSystem.h>
#include <physics/CharacterMoverPool.h>
#include <physics/PhysicsRegistration.h>
#include <physics/components/CharacterController.h>
#include <time/ActorTime.h>
#include <world/GravityFrame.h>
#include <world/transform/TransformPropagation.h>

#include <map>

// Characters on a floor, walked at a velocity, and the crates they carry, in the order a game runs them:
// the carry, the physics step, then the characters.
class CarryScene : public AuthoredJointScene
{
public:
    static constexpr float kEye = 0.7f; // above the capsule's middle
    static constexpr float kStand = 0.92f;
    static constexpr float kSlowed = 0.5f; // the rate of a character with ActorTimeDilated

    CarryScene()
        : Carry({ .Physics = &Simulation(), .Movers = &Step.GetCharacterMovers() })
        , Mover(Step)
        , Verbs(Entities(), Simulation(), Carry)
    {
        InstallPhysicsBackendRelocation(Entities(), Simulation(), Step.GetCharacterMovers());
        Floor = Solid(At(Vec3d(0.0f, -0.5f, 0.0f)), Vec3d(40.0f, 0.5f, 40.0f), std::nullopt);
    }

    EntityId Character(const Vec3d& feet, StoragePartitionId partition = kHere)
    {
        return CharacterStanding(At(feet), partition);
    }

    // Its feet at `feet`, along whose up it stands and falls.
    EntityId CharacterStanding(const Transform3f& feet, StoragePartitionId partition = kHere)
    {
        const EntityId character = Place(feet * At(Vec3d(0.0f, kStand, 0.0f)), partition);
        World& world = Entities();
        world.AddComponent<GravityFrame>(character, GravityFrameTurnedBy(feet.Rotation));
        world.AddComponent<CharacterController>(character, CharacterController{});
        world.AddComponent<LookOrientation>(character, LookOrientation{});
        world.AddComponent<AimOrigin>(character, AimOrigin{ Vec3d(0.0f, kEye, 0.0f) });
        world.AddComponent<MotionRequest>(character, MotionRequest{});
        world.AddComponent<KinematicState>(character, KinematicState{});
        world.AddComponent<SupportState>(character, SupportState{});
        Walks[character] = Vec3d::Zero();
        return character;
    }

    EntityId Box(const Vec3d& position, float mass, float half = 0.25f, StoragePartitionId partition = kHere)
    {
        const EntityId box = Solid(At(position), Vec3d(half, half, half), BodyMotion::Dynamic, partition);
        Entities().TryGet<RigidBody>(box)->Mass = mass;
        return box;
    }

    // In the character's own axes, as its look is.
    void Walk(EntityId character, const Vec3d& velocity) { Walks[character] = velocity; }
    void Look(EntityId character, float yaw, float pitch = 0.0f)
    {
        *Entities().TryGet<LookOrientation>(character) = LookOrientation{ .Yaw = yaw, .Pitch = pitch };
    }
    Vec3d Feet(EntityId character)
    {
        return Reader().TryGet<LocalTransform>(character)->Value.Position - Vec3d(0.0f, kStand, 0.0f);
    }

    VerbAnswer Take(EntityId carrier, EntityId body) { return Verbs.Take(carrier, body).Answer(); }
    VerbAnswer Drop(EntityId carrier, float throwSpeed = 0.0f) { return Verbs.Drop(carrier, throwSpeed).Answer(); }

    // A character at the origin and a box it has just taken up, at rest where it is held.
    void Carried(float mass, float half = 0.25f)
    {
        Carrier = Character(Vec3d::Zero());
        Body = Box(Vec3d(0.0f, half + 0.01f, -1.6f), mass, half);
        Tick(2);
        ASSERT_TRUE(Take(Carrier, Body).Accepted());
        Tick(90);
        ASSERT_TRUE(IsHeld(Carrier));
    }

    bool IsHeld(EntityId carrier) { return Simulation().IsConstraintValid(Carry.ConstraintOf(carrier)); }
    // Nothing is carried and nothing of it is left.
    bool IsOver(EntityId carrier) { return !Verbs.Carrying(carrier) && Carry.HeldCount() == 0; }
    Vec3d HeldAt(EntityId carrier, EntityId body)
    {
        const Aim aim = AimOf(Reader(), carrier);
        const GravityFrame frame = GravityFrameOf(Reader(), carrier);
        return CarryTarget(*Reader().TryGet<BodyCarry>(carrier), frame, aim.Origin,
                           CarryHeadingOf(Reader(), carrier, frame, aim), Simulation().GetLocalBounds(BodyOf(body)))
            .Position;
    }
    float Off(EntityId carrier, EntityId body) { return (PoseOf(body).Position - HeldAt(carrier, body)).Magnitude(); }
    float Off() { return Off(Carrier, Body); }

    BodyCarrySystem Carry;
    CharacterControllerSystem Mover;
    CarryOperations Verbs;
    EntityId Floor;
    EntityId Carrier;
    EntityId Body;
    std::map<EntityId, Vec3d> Walks;

protected:
    void BeforeStep(PhysicsContext& context) override
    {
        for (const auto& [character, walk] : Walks)
        {
            if (!Entities().IsAlive(character))
                continue;
            const SupportState& ground = *Reader().TryGet<SupportState>(character);
            const bool stands = ground.Kind == SupportKind::Stable;
            const GravityFrame frame = GravityFrameOf(Reader(), character);
            const float falling =
                WorldToFrame(frame, Reader().TryGet<KinematicState>(character)->Velocity).Y - 9.81f * kDt;
            MotionRequest& request = *Entities().TryGet<MotionRequest>(character);
            request.Velocity =
                FrameToWorld(frame, Vec3d(walk.X, walk.Y != 0.0f || stands ? walk.Y : falling, walk.Z));
            if (stands)
                request.Velocity += ground.SurfaceVelocity;
            // One on its own clock moves by itself, before anything else.
            if (Reader().HasComponent<ActorTimeDilated>(character))
                (void)Step.GetCharacterMovers().Step(Entities(), character, request, { kDt * kSlowed, kSlowed });
        }
        Carry.Physics(context);
    }
    void AfterStep(PhysicsContext& context) override
    {
        Mover.Physics(context);
        PropagateTransforms(Entities(), context.Partitions, TransformPropagationDomain::Simulation);
    }
    void BeforeResidency(ZoneResidencyContext& context) override { Carry.ZoneResidency(context); }
};
