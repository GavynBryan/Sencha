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
#include <world/transform/DerivedTransform.h>

#include <algorithm>
#include <array>
#include <iterator>
#include <vector>

namespace
{
// Beside each side of the body, level with `seat`, the nearest first, and then on top of it.
std::array<Vec3d, 5> PlacesRound(const PhysicsWorld& physics, PhysicsBodyId body, const CharacterController& shape,
                                 const Vec3d& seat)
{
    const BodyTransform at = physics.GetBodyTransform(body);
    const Aabb3d bounds = physics.GetLocalBounds(body);
    const Vec3d centre = at.Position + at.Rotation.RotateVector(bounds.Center());
    const Quatf toLocal = at.Rotation.Inverse();
    const auto along = [&](const Vec3d& outward) {
        const float side = BoxSupportInterval(bounds, bounds.Center(), toLocal.RotateVector(outward)).Far;
        const float out = side + CapsuleStandOff(shape, outward, Vec3d::Up()) + shape.SkinWidth;
        return seat + outward * (out - (seat - centre).Dot(outward));
    };
    const Vec3d right = at.Rotation.RotateVector(Vec3d::Right());
    const Vec3d forward = at.Rotation.RotateVector(Vec3d::Forward());
    std::array<Vec3d, 5> places{ along(-right), along(right), along(-forward), along(forward), along(Vec3d::Up()) };
    std::ranges::stable_sort(places.begin(), places.end() - 1, {},
                             [&](const Vec3d& place) { return (place - seat).SqrMagnitude(); });
    return places;
}
} // namespace

std::optional<Vec3d> ExitFrom(const World& world, CharacterMoverPool& movers, EntityId occupant, EntityId seat)
{
    const CharacterController* shape = world.TryGetIfRegistered<CharacterController>(occupant);
    const Seat* sits = world.TryGetIfRegistered<Seat>(seat);
    if (shape == nullptr || sits == nullptr)
        return std::nullopt;
    const Transform3f at = ComposeWorldTransform(world, seat);
    const EntityId host = HostOf(world, seat);
    std::vector<Vec3d> places{ at.Position + at.Rotation.RotateVector(sits->Exit) };
    if (const PhysicsBodyLink* link = world.TryGetIfRegistered<PhysicsBodyLink>(host))
        std::ranges::copy(PlacesRound(movers.Physics(), link->Body, *shape, at.Position), std::back_inserter(places));

    for (const Vec3d& place : places)
        if (const std::optional<Vec3d> room =
                RoomToStepOut(movers.Physics(), occupant, host, *shape, Vec3d::Up(), at.Position, place,
                              movers.StaticCollisionOf(world, occupant, place - at.Position)))
            return room;
    return std::nullopt;
}
