#include <zone/DockCrossing.h>

#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/CapsuleReach.h>

#include <algorithm>
#include <cmath>

namespace
{

constexpr float SideEpsilon = ApertureTolerance::PlaneSide;
// Metres from the dock plane a focus must stand before the dock it just crossed counts again.
constexpr float HysteresisDistance = 0.05f;

bool DestinationResident(ZoneId destination, const DockCrossingOptions& options)
{
    if (!options.RequireResidentDestination)
        return true;
    return std::find(options.ResidentPhysicsZones.begin(),
                     options.ResidentPhysicsZones.end(), destination)
        != options.ResidentPhysicsZones.end();
}

float CapsulePlaneSupport(const DockEndpoint& endpoint,
                          const DockCrossingOptions& options)
{
    return CapsuleReachAlong(endpoint.Frame.Normal, std::max(0.0f, options.CapsuleRadius),
                             std::max(0.0f, options.CapsuleHalfHeight), options.CapsuleUp);
}

struct PlaneCrossing
{
    const DockEndpoint* Endpoint = nullptr;
    Vec3d Intersection;
};

// The earliest of `docks` the segment passes through; ties go to the lowest id.
// A one-way dock's closed side counts only when `wrongWay` asks for it.
PlaneCrossing FirstCrossing(std::span<const DockEndpoint> docks, DockId suppressed,
                            Vec3d from, Vec3d to, bool wrongWay)
{
    PlaneCrossing best;
    float bestT = 2.0f;
    for (const DockEndpoint& endpoint : docks)
    {
        if ((!wrongWay && !LetsTravellerIn(endpoint.Side, endpoint.Directions)) || endpoint.Id == suppressed)
            continue;
        const float previousSide = ApertureSignedDistance(endpoint.Frame, from);
        const float currentSide = ApertureSignedDistance(endpoint.Frame, to);
        const float normalMotion = (to - from).Dot(endpoint.Frame.Normal);
        const bool sweptAcross = previousSide < -SideEpsilon
            && currentSide > SideEpsilon;
        // A fixed-step sample can land exactly on the plane. Preserve that
        // crossing evidence for the next outward sample instead of replacing
        // it with an unusable zero-side previous position.
        const bool departedPlane = std::abs(previousSide) <= SideEpsilon
            && currentSide > SideEpsilon && normalMotion > SideEpsilon;
        if (!sweptAcross && !departedPlane)
            continue;
        const float denominator = previousSide - currentSide;
        if (std::abs(denominator) <= SideEpsilon)
            continue;
        const float t = departedPlane ? 0.0f : previousSide / denominator;
        if (t < 0.0f || t > 1.0f)
            continue;
        const Vec3d intersection = departedPlane
            ? from - endpoint.Frame.Normal * previousSide
            : from + (to - from) * t;
        if (!InsideApertureRectangle(endpoint.Frame, ApertureCoordinates(endpoint.Frame, intersection), 0.0f))
            continue;
        if (t < bestT || (t == bestT && best.Endpoint != nullptr
                          && endpoint.Id.Value < best.Endpoint->Id.Value))
        {
            best = { &endpoint, intersection };
            bestT = t;
        }
    }
    return best;
}

DockTraversalStatus StatusOf(CrossingRefusal refusal)
{
    switch (refusal)
    {
    case CrossingRefusal::Direction:
        return DockTraversalStatus::BlockedWrongWay;
    case CrossingRefusal::DestinationNotResident:
    case CrossingRefusal::DestinationNoPhysics:
        return DockTraversalStatus::BlockedDestinationNotReady;
    default:
        return DockTraversalStatus::Refused;
    }
}

} // namespace

DockTraversalResult
AdvanceZoneTraversal(ZoneId current, ZoneTraversalState& state,
                     const WorldPartitionIndex& index, Vec3d position,
                     DockCrossingOptions options)
{
    DockTraversalResult result;
    if (!current.IsValid() || !state.From.has_value())
    {
        state.From = position;
        return result;
    }

    bool suppressedDockStillNear = false;
    for (const DockEndpoint& endpoint : index.DocksFrom(current))
    {
        if (endpoint.Id != state.Suppressed)
            continue;
        const float side = ApertureSignedDistance(endpoint.Frame, position);
        suppressedDockStillNear = std::abs(side) < HysteresisDistance;
        break;
    }
    if (state.Suppressed.IsValid() && !suppressedDockStillNear)
        state.Suppressed = {};

    ZoneId zone = current;
    Vec3d from = *state.From;
    for (;;)
    {
        const std::span<const DockEndpoint> docks = index.DocksFrom(zone);
        result.PlaneTests += static_cast<std::uint32_t>(docks.size());
        const PlaneCrossing crossing =
            FirstCrossing(docks, state.Suppressed, from, position, options.Admit != nullptr);
        if (crossing.Endpoint == nullptr)
            break;
        if (result.Crossings >= options.MaxCrossings)
        {
            result.CapReached = true;
            break;
        }

        const DockEndpoint& endpoint = *crossing.Endpoint;
        const float support = CapsulePlaneSupport(endpoint, options);
        result.Dock = endpoint.Id;
        result.From = zone;
        result.To = endpoint.OtherZone;
        result.CrossingPoint = crossing.Intersection;
        result.SafeSourcePosition = crossing.Intersection
            - endpoint.Frame.Normal * (support + HysteresisDistance);
        result.PlaneNormal = endpoint.Frame.Normal;

        const CrossingAdmission admitted = options.Admit != nullptr ? options.Admit(options.AdmitContext, endpoint)
            : CrossingAdmission{ .Refusal = DestinationResident(endpoint.OtherZone, options)
                                     ? CrossingRefusal::None
                                     : CrossingRefusal::DestinationNotResident };
        if (admitted.Refusal != CrossingRefusal::None)
        {
            result.Status = StatusOf(admitted.Refusal);
            result.Refusal = admitted.Refusal;
            state.From = result.SafeSourcePosition;
            return result;
        }

        result.Status = DockTraversalStatus::Crossed;
        result.Transfer = admitted.Transfer;
        ++result.Crossings;
        zone = endpoint.OtherZone;
        state.Suppressed = endpoint.Id;
        from = crossing.Intersection;
    }

    state.From = position;
    return result;
}
