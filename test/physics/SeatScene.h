#pragma once

#include "AuthoredVehicleScene.h"
#include "VerbRefused.h"

#include <controller/AimFacingSystem.h>
#include <controller/AimOrigin.h>
#include <controller/LookOrientation.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <input/InputActionRegistry.h>
#include <input/InputActionSource.h>
#include <input/InputActionState.h>
#include <movement/CrouchStep.h>
#include <movement/LocomotionMode.h>
#include <movement/MovementIntent.h>
#include <movement/MovementModeSystems.h>
#include <movement/MovementRegistration.h>
#include <physics/CharacterControllerSystem.h>
#include <physics/PhysicsRegistration.h>
#include <seat/Seat.h>
#include <seat/SeatDriving.h>
#include <seat/SeatRelations.h>
#include <seat/SeatSystem.h>
#include <seat/SeatVerbs.h>

#include <world/GravityFrame.h>
#include <world/transform/DerivedTransform.h>

#include <functional>
#include <vector>

// Characters, and cars with seats in them, run as a game runs them: facings, seats, locomotion modes, crouches, the
// step, the characters and then whoever sits.
class SeatScene : public AuthoredVehicleScene
{
public:
    static constexpr float kStand = 0.9f; // of a character's middle over the floor
    static constexpr Vec3d kDriver{ -0.4f, 0.5f, 0.0f };
    static constexpr Vec3d kBeside{ 0.4f, 0.5f, 0.0f };

    SeatScene()
        : Seats(&Step.GetCharacterMovers(), &Step.GetBodiesAtApertures())
        , Mover(Step)
        , Crouches(&Step)
        , Verbs(Entities(), Step.GetCharacterMovers())
    {
        InstallMovementVocabulary(Entities());
        InstallPhysicsBackendRelocation(Entities(), Simulation(), Step.GetCharacterMovers());
        Entities().AddResource<InputActionState>().Configure(2);
        Entities().SetResource(
            VehicleInputActions{ .Drive = InputActionRegistry::IdAt(0), .Handbrake = InputActionRegistry::IdAt(1) });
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
        world.AddComponent<CharacterController>(character, CharacterController{});
        // This brings the rest of what a character walks with.
        world.AddComponent<CharacterMovement>(character, CharacterMovement{ .Mode = Modes().FreeMode() });
        world.AddComponent<CharacterCrouch>(character, CharacterCrouch{});
        world.AddComponent<LookOrientation>(character, LookOrientation{});
        world.AddComponent<AimFacing>(character, AimFacing{});
        world.AddComponent<GameplayTagContainer>(character, GameplayTagContainer{});
        EXPECT_TRUE(SetGravityFrame(world, character, feet.Rotation, { "test" }));
        Characters.push_back(character);
        return character;
    }
    // One whose input comes from this machine.
    EntityId Player(const Vec3d& feet) { return PlayerStanding(At(feet)); }
    EntityId PlayerStanding(const Transform3f& feet)
    {
        const EntityId player = CharacterStanding(feet);
        Entities().AddComponent<InputActionSourceRef>(player, InputActionSourceRef{});
        return player;
    }

    EntityId SeatIn(EntityId host, const Vec3d& at, bool drives, const Quatf& turned = Quatf::Identity())
    {
        const EntityId seat = Place(At(at, turned), Reader().GetEntityPartition(host));
        Entities().AddComponent<Parent>(seat, { host });
        Entities().AddComponent<Seat>(seat, Seat{ .Drives = drives });
        return seat;
    }
    // A car that has come to rest, with two seats, and falls the way `gravity` says.
    void ParkACar(const Transform3f& pose = At(Vec3d(0.0f, kRide, 0.0f)), const GravityFrame& gravity = {})
    {
        Car = Drivable(kCar, pose);
        InheritGravityFrame(Entities(), Car, gravity);
        Driving = SeatIn(Car, kDriver, true);
        Beside = SeatIn(Car, kBeside, false);
        Tick(60);
    }
    // And someone in it.
    void Board(EntityId character, EntityId seat)
    {
        ASSERT_TRUE(Enter(character, seat).Accepted());
        Tick(2);
    }

    VerbAnswer Enter(EntityId occupant, EntityId seat) { return Verbs.Enter(occupant, seat).Answer(); }
    VerbAnswer Leave(EntityId occupant) { return Verbs.Leave(occupant).Answer(); }

    const LocomotionModeRegistry& Modes() { return *Reader().TryGetResource<LocomotionModeRegistry>(); }
    bool IsIn(EntityId occupant, EntityId seat)
    {
        return (Middle(occupant) - ComposeWorldTransform(Reader(), seat).Position).Magnitude() < 1e-4f;
    }
    // It walks again, and nothing of its sitting is left.
    bool IsOnFoot(EntityId character)
    {
        return !Verbs.Seated(character) && !Reader().HasComponent<CharacterMoverSuspended>(character)
            && Reader().TryGet<CharacterMovement>(character)->Mode == Modes().FreeMode();
    }
    Vec3d Middle(EntityId character) { return Reader().TryGet<LocalTransform>(character)->Value.Position; }
    Vec3d VelocityOf(EntityId character) { return Reader().TryGet<KinematicState>(character)->Velocity; }
    float YawOf(EntityId character) { return Reader().TryGet<LookOrientation>(character)->Yaw; }
    const VehicleControls& Controls(EntityId vehicle) { return *Reader().TryGet<VehicleControls>(vehicle); }

    AimFacingSystem Facings;
    SeatSystem Seats;
    CharacterControllerSystem Mover;
    CharacterCrouchSystem Crouches;
    LocomotionModeTransitionSystem Transitions;
    SeatOperations Verbs;
    std::vector<EntityId> Characters;
    EntityId Car;
    EntityId Driving;
    EntityId Beside;
    // What the keys hold.
    Vec2d Stick = Vec2d::Zero();
    bool Handbrake = false;
    std::function<void()> AfterSettling;

protected:
    void BeforeStep(PhysicsContext& context) override
    {
        InputActionState& input = Entities().GetResource<InputActionState>();
        const std::span<InputActionValue> values = input.BeginTick(context.Time.TickIndex);
        values[0] = { .X = Stick.X, .Y = Stick.Y };
        values[1] = { .Flags = Handbrake ? InputActionFlags::Held : InputActionFlags::None };
        FixedLogicContext logic{ .Config = context.Config, .Runtime = context.Runtime, .Time = context.Time,
                                 .Entities = context.Entities, .Partitions = context.Partitions };
        Facings.FixedLogic(logic);
        Seats.FixedLogic(logic);
        if (AfterSettling)
            AfterSettling();
        Transitions.FixedLogic(logic);
        Crouches.Step(Entities(), context.Partitions, kDt);
        std::erase_if(Characters, [&](EntityId character) { return !Entities().IsAlive(character); });
        for (const EntityId character : Characters)
        {
            const bool stands = Reader().TryGet<SupportState>(character)->Kind == SupportKind::Stable;
            const GravityFrame frame = GravityFrameOf(Reader(), character);
            Vec3d velocity = WorldToFrame(frame, Reader().TryGet<KinematicState>(character)->Velocity);
            velocity.Y = stands ? 0.0f : velocity.Y - 9.81f * kDt;
            Entities().TryGet<MotionRequest>(character)->Velocity = FrameToWorld(frame, velocity);
        }
    }
    void AfterStep(PhysicsContext& context) override
    {
        Mover.Physics(context);
        Seats.Physics(context);
        PropagateTransforms(Entities(), context.Partitions, TransformPropagationDomain::Simulation);
    }
};
