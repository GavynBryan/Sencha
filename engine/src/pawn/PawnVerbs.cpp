#include <pawn/PawnVerbs.h>

#include <controller/Aim.h>
#include <ecs/World.h>
#include <math/geometry/3d/RigidMapping.h>
#include <movement/components/CharacterFacts.h>
#include <pawn/PlayerStart.h>
#include <world/relocation/Relocation.h>

VerbAdmission PawnOperations::ReturnToStart(EntityId target)
{
    World& world = *Entities;
    if (!world.IsAlive(target))
        return VerbAdmission::Refused;
    // The start in the character's own zone, else wherever the level put one.
    std::optional<ArrivalPointPlace> start = FindPlayerStarts(world, world.GetEntityPartition(target)).First;
    if (!start)
        start = FindPlayerStarts(world).First;
    if (!start || PlaceEntity(world, target, start->Place.Position) != PlacementOutcome::Placed)
        return VerbAdmission::Refused;
    FaceYaw(world, target, YawAboutWorldUp(start->Place.Rotation));
    if (KinematicState* motion = world.IsRegistered<KinematicState>() ? world.TryGet<KinematicState>(target) : nullptr)
        motion->Velocity = Vec3d::Zero();
    return VerbAdmission::Accepted;
}
