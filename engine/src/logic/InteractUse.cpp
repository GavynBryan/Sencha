#include <logic/InteractUse.h>

#include <authored/AuthoredApi.h>
#include <ecs/World.h>
#include <zone/OwnedRay.h>

#include <array>
#include <string>

UseCandidate FindUseCandidate(AuthoredEventDispatcher& events, const World& world, const PhysicsQueries& physics,
                              const LocalCollisionSets* sets, EntityId activator, const Aim& ray, float range)
{
    UseCandidate candidate;
    if (!(range > 0.0f))
        return candidate;
    const std::array<EntityId, 1> ignored{ activator };
    const PhysicsQueryFilter filter{ .IncludeTriggers = false, .IgnoreEntities = ignored };
    const LinkedRaycastHit traced =
        RaycastFromOwner(world, activator, physics, sets, ray.Origin, ray.Direction, range, filter).Ray;
    const RaycastHit& hit = traced.Hit;
    if (!hit.Hit || !hit.Entity.IsValid())
        return candidate;
    const AuthoredEventAvailability availability = events.Availability(hit.Entity, InteractUse{ activator });
    if (availability.Readiness == AuthoredEventReadiness::Unanswered)
        return candidate;
    candidate.Target = hit.Entity;
    candidate.Point = hit.Point;
    candidate.Distance = hit.Distance;
    candidate.Availability = availability;
    candidate.Through = traced.Through;
    return candidate;
}

InteractUseOperations::InteractUseOperations(const World& world, const PhysicsWorld& physics,
                                             AuthoredEventDispatcher& events, const LocalCollisionSets* sets)
    : Entities(&world)
    , Physics(physics)
    , Events(&events)
    , Sets(sets)
{
}

VerbAdmission InteractUseOperations::Use(EntityId activator, float range, std::optional<Vec3d> origin,
                                         std::optional<Vec3d> direction)
{
    Aim ray = AimOf(*Entities, activator);
    if (origin.has_value())
        ray.Origin = *origin;
    if (direction.has_value())
        ray.Direction = *direction;
    const float length = ray.Direction.Magnitude();
    if (!(length > 1.0e-6f))
        return VerbAdmission::InvalidArguments;
    ray.Direction = ray.Direction / length;

    const UseCandidate candidate = FindUseCandidate(*Events, *Entities, Physics, Sets, activator, ray, range);
    if (!candidate.Target.IsValid() || candidate.Availability.Readiness != AuthoredEventReadiness::Available)
        return VerbAdmission::Refused;
    const AuthoredEventReceipt receipt = Events->Announce(candidate.Target, InteractUse{ activator });
    if (receipt.Admitted > 0)
        return VerbAdmission::Accepted;
    return receipt.NoRoom > 0 ? VerbAdmission::QueueFull : VerbAdmission::Refused;
}
