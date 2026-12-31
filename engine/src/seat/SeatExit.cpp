#include <seat/SeatExit.h>

#include <ecs/World.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <movement/CharacterRoom.h>
#include <physics/CharacterMoverPool.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/CharacterController.h>
#include <physics/components/PhysicsBodyLink.h>
#include <seat/Seat.h>
#include <seat/SeatRelations.h>
#include <seat/SeatsThroughLinks.h>
#include <world/GravityFrame.h>
#include <world/transform/DerivedTransform.h>
#include <zone/ResolvedLinks.h>

#include <algorithm>
#include <array>
#include <iterator>
#include <span>
#include <vector>

namespace
{
// Beside each side of the body, level with `seat`, the nearest first, and then on top of it by `up`.
std::array<Vec3d, 5> PlacesRound(const Aabb3d& bounds, const Transform3f& at, const CharacterController& shape,
                                 const Vec3d& seat, const Vec3d& up)
{
    const Vec3d centre = at.Position + at.Rotation.RotateVector(bounds.Center());
    const Quatf toLocal = at.Rotation.Inverse();
    const auto along = [&](const Vec3d& outward) {
        const float side = BoxSupportInterval(bounds, bounds.Center(), toLocal.RotateVector(outward)).Far;
        const float out = side + CapsuleStandOff(shape, outward, up) + shape.SkinWidth;
        return seat + outward * (out - (seat - centre).Dot(outward));
    };
    const Vec3d right = at.Rotation.RotateVector(Vec3d::Right());
    const Vec3d forward = at.Rotation.RotateVector(Vec3d::Forward());
    std::array<Vec3d, 5> places{ along(-right), along(right), along(-forward), along(forward), along(up) };
    NearestFirst(std::span(places).first(4), seat);
    return places;
}
// A place past an opening is not where it seems from here.
bool IsPastAnOpening(const World& world, const Vec3d& from, const Vec3d& place)
{
    const ResolvedLinks* links = world.TryGetResource<ResolvedLinks>();
    return links != nullptr
        && FirstApertureCrossing(links->Active(), links->Waiting(), from, place, ApertureTolerance::CollisionCut,
                                 [](const ResolvedLinkEnd& end) { return end.Participation.Physics; });
}
} // namespace

std::optional<Vec3d> ExitFrom(const World& world, CharacterMoverPool& movers, EntityId occupant, EntityId seat)
{
    const CharacterController* shape = world.TryGetIfRegistered<CharacterController>(occupant);
    const Seat* sits = world.TryGetIfRegistered<Seat>(seat);
    if (shape == nullptr || sits == nullptr)
        return std::nullopt;
    const Transform3f toOccupant = VehicleSpaceToOccupant(world, occupant);
    const Transform3f at = toOccupant * ComposeWorldTransform(world, seat);
    const EntityId host = HostOf(world, seat);
    const Vec3d up = UpOf(world, occupant);
    std::vector<Vec3d> places{ at.Position + at.Rotation.RotateVector(sits->Exit) };
    if (const PhysicsBodyLink* link = world.TryGetIfRegistered<PhysicsBodyLink>(host))
    {
        const BodyTransform body = movers.Physics().GetBodyTransform(link->Body);
        std::ranges::copy(PlacesRound(movers.Physics().GetLocalBounds(link->Body),
                                      toOccupant * Transform3f{ body.Position, body.Rotation, Vec3d::One() }, *shape,
                                      at.Position, up),
                          std::back_inserter(places));
    }
    std::erase_if(places, [&](const Vec3d& place) { return IsPastAnOpening(world, at.Position, place); });

    for (const Vec3d& place : places)
        if (const std::optional<Vec3d> room =
                RoomToStepOut(movers.Physics(), occupant, host, *shape, up, at.Position, place,
                              movers.StaticCollisionOf(world, occupant, place - at.Position)))
            return room;
    return std::nullopt;
}
