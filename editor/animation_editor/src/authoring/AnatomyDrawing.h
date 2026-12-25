#pragma once

#include "authoring/AnatomyPlacement.h"

#include <cstddef>
#include <optional>

class PixelProjection;
struct AnatomyReading;
struct AnimationStageMarks;

// A body over its character: its parts, the guess's ghosts, what each hangs from and what is wrong with it.
struct DrawnBody
{
    PosedCharacter Posed;
    const AnatomyReading& Reading;
    std::optional<std::size_t> Picked;
    std::size_t PickedShape = 0; // of the picked part
    std::optional<AnatomyHit> Pointed;

    void Draw(const PixelProjection& view, AnimationStageMarks& marks) const;
};

// What a part's joint allows, how much of it the clips use, and where the part is in it now.
void DrawJoint(const PlacedJoint& joint, const AnatomyJoint& allowed, const PixelProjection& view,
               AnimationStageMarks& marks);

// The middle of a part's first shape, where what it hangs from is drawn to and from.
[[nodiscard]] std::optional<Vec3d> MiddleOfPart(const PosedCharacter& posed, const AnatomyReading& reading,
                                                std::size_t part);
