#pragma once

#include <math/Vec.h>
#include <zone/WorldPartitionIndex.h>

#include <cstdint>
#include <optional>
#include <span>

// Docks one sweep may cross before it stops in the zone it has reached. A
// sweep that would cross more reports CapReached.
inline constexpr std::uint32_t kMaxDockCrossingsPerSweep = 4;

// What a sweep carries from one call to the next. The zone is not here: the
// caller owns it (a focus records it; an entity's partition is it).
struct ZoneTraversalState
{
    // Empty until a real sample: a sweep needs somewhere it actually came from.
    std::optional<Vec3d> From{};
    DockId Suppressed{};
};

enum class DockTraversalStatus : uint8_t
{
    None,
    Crossed,
    BlockedDestinationNotReady,
    // Through a one-way dock against its direction, with RefuseWrongWay.
    BlockedWrongWay,
};

// After a crossing, From is the zone last left and To the zone reached. When
// held back, From is the zone the sweep stays in and To the zone it was refused.
struct DockTraversalResult
{
    DockTraversalStatus Status = DockTraversalStatus::None;
    DockId Dock{};
    ZoneId From{};
    ZoneId To{};
    Vec3d CrossingPoint{};
    Vec3d SafeSourcePosition{};
    Vec3d PlaneNormal{};
    std::uint32_t Crossings = 0;
    std::uint32_t PlaneTests = 0;
    bool CapReached = false;
};

struct DockCrossingOptions
{
    float CapsuleRadius = 0.0f;
    float CapsuleHalfHeight = 0.0f;
    std::span<const ZoneId> ResidentPhysicsZones{};
    bool RequireResidentDestination = false;
    // A passage the wrong way through a one-way dock is held back, not ignored.
    bool RefuseWrongWay = false;
    std::uint32_t MaxCrossings = kMaxDockCrossingsPerSweep;
};

[[nodiscard]] DockTraversalResult
AdvanceZoneTraversal(ZoneId current, ZoneTraversalState& state,
                     const WorldPartitionIndex& index, Vec3d position,
                     DockCrossingOptions options = {});

[[nodiscard]] inline ZoneId ZoneReached(ZoneId current, const DockTraversalResult& result)
{
    switch (result.Status)
    {
    case DockTraversalStatus::None:
        return current;
    case DockTraversalStatus::Crossed:
        return result.To;
    case DockTraversalStatus::BlockedDestinationNotReady:
    case DockTraversalStatus::BlockedWrongWay:
        return result.From;
    }
    return current;
}
