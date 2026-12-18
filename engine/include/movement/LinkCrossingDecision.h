#pragma once

#include <math/Vec.h>
#include <math/geometry/3d/Transform3d.h>
#include <movement/LinkCrossingLog.h>
#include <movement/components/LinkCrossing.h>
#include <zone/ResolvedLinks.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

// What one sweep does to a character's crossing, decided from values alone
// (docs/zone/links.md, "State").

// What a sweep shows of one aperture, the least telling first.
enum class ApertureContact : std::uint8_t
{
    // The link no longer resolves at it.
    Gone,
    Apart,
    Touching,
    // The centre is behind the plane outside the rectangle the capsule fits: it came in through the rim band.
    CentreBehind,
    // The centre went through that rectangle, front to back.
    CentrePassed,
};

[[nodiscard]] constexpr bool CentreReachedPlane(ApertureContact contact)
{
    return contact >= ApertureContact::CentreBehind;
}

// Where a centre that passed into an end of an active link comes out.
struct LinkArrival
{
    Transform3f Mapping{};
    ZoneId Zone{};
    // The swept centre carried through, and where it is placed.
    Vec3d Carried = Vec3d::Zero();
    Vec3d Centre = Vec3d::Zero();
    // Where along the sweep the drawn pose, blended from its start to `Centre`, crosses the entry plane.
    float SweepFraction = 0.0f;
    bool StoppedAtSecondAperture = false;
};

// What a sweep shows of the aperture its character is judged at.
struct ApertureSight
{
    ResolvedLinkEnd End{};
    ApertureContact Contact = ApertureContact::Apart;
    // Nothing stands under what an aperture in a floor keeps from crossing.
    bool InFloor = false;
    // None unless the centre passed, nor at an end still waiting for its other zone.
    std::optional<LinkArrival> Arrival{};
};

enum class CrossingAction : std::uint8_t
{
    None,
    GoThrough,
    // Keep the centre in front of the plane.
    Hold,
    // Put it beside the aperture, which lies in a floor.
    PutOnRim,
};

struct CrossingDecision
{
    LinkCrossing Next{};
    CrossingAction Action = CrossingAction::None;

    [[nodiscard]] std::span<const LinkCrossingEvent> Events() const { return std::span(Recorded).first(Count); }
    void Record(const LinkCrossingEvent& event) { Recorded[Count++] = event; }

private:
    // At most: the end of a crossing left behind, the centre behind the plane, the hold, the overlap begun.
    std::array<LinkCrossingEvent, 4> Recorded{};
    std::size_t Count = 0;
};

// What follows for `crossing` from `seen`, where `refusal` is why the link would not take
// the character. Its events name no entity. A relocation that refuses is decided again with
// CrossingRefusal::RelocationRefused, as any other refusal.
[[nodiscard]] CrossingDecision DecideLinkCrossing(const LinkCrossing& crossing, const ApertureSight& seen,
                                                  CrossingRefusal refusal);
