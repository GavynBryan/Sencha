#pragma once

#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/Transform3d.h>
#include <zone/WorldPartitionIds.h>

#include <cstdint>
#include <optional>
#include <string_view>

struct CharacterController;
struct WorldLink;

// Both ends of a link, each a frame that passes CheckApertureFrame.
struct LinkEndFrames
{
    ApertureFrame A;
    ApertureFrame B;

    [[nodiscard]] const ApertureFrame& At(DockSide end) const { return end == DockSide::A ? A : B; }
};

// 'A' or 'B', as sheets and messages name an end.
[[nodiscard]] char LetterOfLinkEnd(DockSide end);

enum class StandsOn : std::uint8_t
{
    Floor,
    Wall,
    Ceiling,
    Slope,
};

// As a sentence says it after "stands on": "the floor", "a wall".
[[nodiscard]] std::string_view WordsForGround(StandsOn ground);

// Somebody who has just come out of a link: docs/zone/links.md, "Who arrives, and how they stand".
struct ExpectedArrival
{
    // The middle of their body, just clear of the opening, and the way they stand and face.
    Transform3f Pose;
    StandsOn Ground = StandsOn::Floor;
};

// `person` as they come out of `end`. None where the link lets nobody out there.
[[nodiscard]] std::optional<ExpectedArrival> ExpectedArrivalAt(const WorldLink& link, const LinkEndFrames& ends,
                                                               DockSide end, const CharacterController& person);
