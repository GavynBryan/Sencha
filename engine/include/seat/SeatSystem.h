#pragma once

#include <ecs/EntityId.h>
#include <ecs/Query.h>
#include <math/geometry/3d/Transform3d.h>
#include <physics/components/CharacterMoverSuspended.h>
#include <seat/Seat.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

class CharacterMoverPool;
class StoragePartitionSet;
class World;
struct FixedLogicContext;
struct PhysicsContext;

// Keeps whoever has a SeatOccupancy in their seat, and gives the vehicle the input of whoever is in its
// driving seat (docs/gameplay/seats.md).
class SeatSystem
{
public:
    explicit SeatSystem(CharacterMoverPool* movers)
        : Movers(movers)
    {
    }

    // After what seats and unseats, and before locomotion modes change.
    void FixedLogic(FixedLogicContext& ctx);
    // After the step and the characters have moved.
    void Physics(PhysicsContext& ctx);

    [[nodiscard]] std::size_t SeatedCount() const { return Sittings.size(); }

private:
    struct Sitting
    {
        EntityId Occupant{};
        EntityId Seat{};
        std::uint32_t OccupantSerial = 0;
        std::uint32_t SeatSerial = 0;
        Transform3f Last = Transform3f::Identity(); // the seat, as it was last tick
        bool IsPlaced = false;
    };
    // What a SeatOccupancy names; no seat where it is not here.
    struct Claim
    {
        EntityId Occupant{};
        EntityId Seat{};
    };

    void SettleClaims(World& world, const StoragePartitionSet& partitions);
    // None when the claim cannot stand.
    [[nodiscard]] std::optional<Sitting> Settle(const World& world, const Claim& claim) const;
    void StandUpTheUnseated(World& world, const StoragePartitionSet& partitions);
    void Drive(World& world);
    void Place(World& world, Sitting& sitting, float dt);

    CharacterMoverPool* Movers;
    std::vector<Sitting> Sittings; // sorted by occupant
    std::vector<EntityId> Driven;
    std::optional<Query<With<CharacterMoverSuspended>, Without<SeatOccupancy>>> Unseated;
    // Kept between ticks to spare an allocation each.
    std::vector<Sitting> SatBefore;
    std::vector<EntityId> DrivenBefore;
    std::vector<Claim> Claims;
    std::vector<EntityId> Standing;
};
