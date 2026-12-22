#pragma once

#include <math/Vec.h>
#include <movement/LinkCrossingLog.h>
#include <movement/components/LinkCrossing.h>

#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

// What one sweep does to a character's crossing, decided from values alone
// (docs/zone/links.md, "State").

// What a sweep shows of one aperture, the least telling first. CentreReachedPlane and
// the choice of the most telling aperture compare these by their order.
enum class ApertureContact : std::uint8_t
{
    // The link no longer resolves at it.
    Gone,
    // The capsule does not reach the plane.
    Apart,
    // The capsule reaches the plane within the rectangle; the centre is in front.
    Touching,
    // The centre is behind the plane outside the rectangle it may pass through, having come in past its edge.
    CentreBehind,
    // The centre went front to back through that rectangle, or began in front and is already behind inside it.
    CentrePassed,
};

[[nodiscard]] constexpr bool CentreReachedPlane(ApertureContact contact)
{
    return contact >= ApertureContact::CentreBehind;
}

// Where a centre that passed comes out, as far as the decision reports it.
struct ArrivalPlace
{
    ZoneId Zone{};
    Vec3d Centre = Vec3d::Zero();
};

// What a sweep shows of the aperture its character is judged at.
struct ApertureSight
{
    LinkId Link{};
    DockSide Side = DockSide::A;
    ApertureContact Contact = ApertureContact::Apart;
    // The aperture lies in a floor, so a character kept from crossing has nothing under it.
    // Known only once the capsule reached the plane.
    bool InFloor = false;
    // Its foot reached the plane or its centre passed, having fallen through a floor before, and it touches
    // a side of the rim it steers for and that has room.
    bool CaughtByRim = false;
    // Set for a centre that passed, unless the zone past the end is not resident.
    std::optional<ArrivalPlace> Arrival{};
};

// What is done to a character. One that is refused is held in front of the plane; over an
// opening in a floor it would hang there, so it is put on the rim first if that has room.
enum class CrossingAction : std::uint8_t
{
    None,
    GoThrough,
    // The centre ApertureStandOff in front of the plane, its velocity into the plane removed.
    HoldInFront,
    // Standing beside the aperture with no velocity, for one that slipped in past the edge unrefused.
    PutOnRimElseLeave,
    PutOnRimElseHoldInFront,
    // Standing at the edge it steered for, with no velocity.
    CatchOnRim,
};

struct CrossingDecision
{
    LinkCrossing Next{};
    CrossingAction Action = CrossingAction::None;

    [[nodiscard]] std::span<const LinkCrossingEvent> Events() const { return std::span(Recorded).first(Count); }
    void Record(const LinkCrossingEvent& event)
    {
        assert(Count < Recorded.size() && "a sweep records at most four events");
        Recorded[Count++] = event;
    }

private:
    // At most: the end of a crossing left behind, the centre behind the plane, the hold, the overlap begun.
    std::array<LinkCrossingEvent, 4> Recorded{};
    std::size_t Count = 0;
};

// Whether the character came through and its sweep leaves it clearing the exit: the
// refusal plays no part in what follows.
[[nodiscard]] bool ClearingItsExit(const LinkCrossing& crossing, const ApertureSight& seen);

// What follows for `crossing` from `seen`, where `refusal` is why the link would not take
// the character. Its events name no entity. A relocation that refuses is decided again
// with CrossingRefusal::RelocationRefused, as any other refusal. Going through an aperture
// in a floor sets FellThrough, and nothing here clears it.
[[nodiscard]] CrossingDecision DecideLinkCrossing(const LinkCrossing& crossing, const ApertureSight& seen,
                                                  CrossingRefusal refusal);
