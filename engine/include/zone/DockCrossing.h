#pragma once

#include <math/Vec.h>
#include <zone/CrossingAdmission.h>
#include <zone/CrossingRefusal.h>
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
    // Through a one-way dock against its direction, when an admission is asked.
    BlockedWrongWay,
    // Any other refusal by the admission; the result names it.
    Refused,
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
    CrossingRefusal Refusal = CrossingRefusal::None;
    // With an admission: the zone the last dock crossed names as the one storing the entity after, if any.
    std::optional<ZoneId> Transfer{};
};

// Asked at each dock a sweep would cross, from the zone it has reached so far.
using DockAdmissionFn = CrossingAdmission (*)(const void* context, const DockEndpoint& dock);

struct DockCrossingOptions
{
    float CapsuleRadius = 0.0f;
    float CapsuleHalfHeight = 0.0f;
    // Unit. The way the capsule stands.
    Vec3d CapsuleUp = Vec3d::Up();
    std::span<const ZoneId> ResidentPhysicsZones{};
    bool RequireResidentDestination = false;
    std::uint32_t MaxCrossings = kMaxDockCrossingsPerSweep;
    // With an admission every dock is asked, either way, in place of the two
    // checks above, and a refusal holds the sweep back; without one a passage
    // the wrong way through a one-way dock is ignored.
    DockAdmissionFn Admit = nullptr;
    const void* AdmitContext = nullptr;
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
    case DockTraversalStatus::Refused:
        return result.From;
    }
    return current;
}
