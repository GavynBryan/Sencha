#pragma once

#include <math/Vec.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/Transform3d.h>
#include <zone/WorldPartitionIds.h>

#include <optional>

struct CharacterController;
struct WorldLink;

// Both ends of a link, each a frame that passes CheckApertureFrame.
struct LinkEndFrames
{
    ApertureFrame A;
    ApertureFrame B;
};

// Somebody who has just come out of a link: docs/zone/links.md, "Who arrives, and how they stand".
struct LinkArrival
{
    // The middle of their body, just clear of the opening, and the way they stand and face.
    Transform3f Pose;
    // Exactly the World's up where they fall as the World does.
    Vec3d Up;
};

// Where `person` is after going in at `entered`. None where the link lets nobody in there.
[[nodiscard]] std::optional<LinkArrival> ArrivalThrough(const WorldLink& link, const LinkEndFrames& ends,
                                                        DockSide entered, const CharacterController& person);
