#include <seat/SeatRegistration.h>

#include <abilities/AbilitySystem.h>
#include <app/EngineSchedule.h>
#include <logic/ResponsesSystem.h>
#include <movement/MovementModeSystems.h>
#include <physics/CharacterControllerSystem.h>
#include <physics/PhysicsStepSystem.h>
#include <physics/SensorOverlapSystem.h>
#include <seat/SeatSystem.h>

SeatSystem& RegisterSeatSystem(EngineSchedule& schedule, PhysicsStepSystem& physics)
{
    SeatSystem& seats =
        schedule.Register<SeatSystem>(&physics.GetCharacterMovers(), &physics.GetBodiesAtApertures());
    schedule.After<SeatSystem, AbilitySystem>();
    schedule.After<SeatSystem, ResponsesSystem>();
    if (schedule.Has<LocomotionModeTransitionSystem>())
        schedule.After<LocomotionModeTransitionSystem, SeatSystem>();

    schedule.After<SeatSystem, PhysicsStepSystem>();
    if (schedule.Has<CharacterControllerSystem>())
        schedule.After<SeatSystem, CharacterControllerSystem>();
    if (schedule.Has<SensorOverlapSystem>())
        schedule.After<SensorOverlapSystem, SeatSystem>();
    return seats;
}
