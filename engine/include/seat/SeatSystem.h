#pragma once

#include <ecs/EntityId.h>
#include <ecs/Query.h>
#include <math/geometry/3d/Transform3d.h>
#include <movement/LinkTraversal.h>
#include <physics/LocalCollisionSets.h>
#include <physics/components/CharacterMoverSuspended.h>
#include <seat/Seat.h>

#include <cstdint>
#include <optional>
#include <vector>

class BodiesAtApertures;
class CharacterMoverPool;
class StoragePartitionSet;
class World;
struct FixedLogicContext;
struct FixedSimTime;
struct GravityFrame;
struct PhysicsContext;

// Keeps whoever has a SeatOccupancy in their seat, and gives the vehicle the input of whoever is in its
// driving seat (docs/gameplay/seats.md).
class SeatSystem
{
public:
    // Without `apertures` no vehicle goes through a link.
    explicit SeatSystem(CharacterMoverPool* movers, const BodiesAtApertures* apertures = nullptr)
        : Movers(movers)
        , AtApertures(apertures)
    {
    }

    // After what seats and unseats, and before locomotion modes change.
    void FixedLogic(FixedLogicContext& ctx);
    // Once the bodies the step moved have crossed their links: takes whoever sits through the ones their seat
    // passed. LinkTraversalSystem calls it before it answers the tick's crossings.
    void FollowThroughLinks(World& world);
    // After the step, the characters have moved and the links are crossed.
    void Physics(PhysicsContext& ctx);

private:
    struct Sitting
    {
        EntityId Occupant{};
        EntityId Seat{};
        EntityId Host{};
        std::uint32_t OccupantSerial = 0;
        std::uint32_t SeatSerial = 0;
        Transform3f Last = Transform3f::Identity(); // the seat, as it was for them last tick
        // The aperture between the vehicle's middle and the seat, gone in by from the vehicle.
        std::optional<LocalCollisionKey> Through{};
        bool IsPlaced = false;
        bool SatDownInPlay = false; // and not in a save, which has them looking about already
    };
    // What a SeatOccupancy names; no seat where it is not here.
    struct Claim
    {
        EntityId Occupant{};
        EntityId Seat{};
        bool WasHere = false;
    };

    void SettleClaims(World& world, const StoragePartitionSet& partitions);
    // None when the claim cannot stand.
    [[nodiscard]] std::optional<Sitting> Settle(const World& world, const Claim& claim) const;
    void StandUpTheUnseated(World& world, const StoragePartitionSet& partitions);
    void Drive(World& world);
    // False when no link leads any more to where they sit.
    [[nodiscard]] bool Follow(World& world, Sitting& sitting);
    // The aperture between the middle of the vehicle and `seat`, where the seat is in the vehicle's own space.
    [[nodiscard]] std::optional<LocalCollisionKey> OpeningBefore(const World& world, const Sitting& sitting,
                                                                 const Vec3d& seat) const;
    // One who has only just sat down may have come to the seat as it is seen past the opening, `beyond` it.
    static void StartOnTheirSide(const World& world, Sitting& sitting, const LocalCollisionKey& opening,
                                 const Transform3f& beyond, const Transform3f& seat);
    // The aperture the vehicle came out of this tick.
    [[nodiscard]] std::optional<LocalCollisionKey> CameOutOf(EntityId host) const;
    // Takes the occupant through every link between it and its seat, which its host may have moved through one more.
    [[nodiscard]] bool TakeToSeat(World& world, Sitting& sitting, const std::optional<LocalCollisionKey>& hostEntered,
                                  const std::optional<LocalCollisionKey>& opening, const Vec3d& place);
    [[nodiscard]] bool TakeThrough(World& world, Sitting& sitting, const LocalCollisionKey& entered, LinkWay way,
                                   const Vec3d& to);
    void Place(World& world, Sitting& sitting, const FixedSimTime& time);
    // Has the occupant fall as what they sit in does, if it falls, and answers how they fall now.
    static GravityFrame TakeVehiclesGravity(World& world, const Sitting& sitting, std::uint64_t tick);
    static void LookTheWayTheSeatFaces(World& world, const Sitting& sitting, const GravityFrame& frame);

    CharacterMoverPool* Movers;
    const BodiesAtApertures* AtApertures;
    std::vector<Sitting> Sittings; // sorted by occupant
    std::vector<EntityId> Driven;
    std::optional<Query<With<CharacterMoverSuspended>, Without<SeatOccupancy>>> Unseated;
    // Kept between ticks to spare an allocation each.
    std::vector<Sitting> SatBefore;
    std::vector<EntityId> DrivenBefore;
    std::vector<Claim> Claims;
    std::vector<EntityId> Standing;
};
