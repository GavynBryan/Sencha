#pragma once

#include "authoring/AnatomyPlacement.h"

#include <cstddef>
#include <optional>
#include <vector>

class PixelProjection;
struct AnatomyReading;
struct AnimationStageMarks;

// A body over its character: its parts, the guess's ghosts, what each hangs from, a mark where something is wrong,
// and words on what is picked or pointed at.
struct DrawnBody
{
    PosedCharacter Posed;
    const AnatomyReading& Reading;
    std::optional<std::size_t> Picked;
    std::size_t PickedShape = 0; // of the picked part
    std::optional<AnatomyHit> Pointed;
    std::vector<std::size_t> Offered{}; // of the ghosts, those a click would keep
    std::optional<std::size_t> Across{}; // from the picked part, where it changes with it
    bool Alone = false;                  // nothing but the picked part's shapes

    void Draw(const PixelProjection& view, AnimationStageMarks& marks) const;
};

// Where the view looks from, which a see-through fill is laid out for.
[[nodiscard]] Vec3d EyeOf(const PixelProjection& view);
// The middle of a part's first shape, where what it hangs from is drawn to and from.
[[nodiscard]] std::optional<Vec3d> MiddleOfPart(const PosedCharacter& posed, const AnatomyReading& reading,
                                                std::size_t part);
