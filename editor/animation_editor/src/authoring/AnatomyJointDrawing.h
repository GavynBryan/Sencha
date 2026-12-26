#pragma once

#include <math/Vec.h>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

class PixelProjection;
struct AnatomyJoint;
struct AnimationStageMarks;
struct PlacedJoint;
struct PosedMoments;

// Some of AnimationStageMarks::Strokes, and what they show.
struct NamedStrokes
{
    std::string Says;
    std::size_t First = 0;
    std::size_t End = 0;
    bool Warns = false;
};

// What a part's joint allows, how much of it the clips use, and where the part is in it now.
[[nodiscard]] std::vector<NamedStrokes> DrawJoint(const PlacedJoint& joint, const AnatomyJoint& allowed,
                                                  const PosedMoments& moments, const PixelProjection& view,
                                                  AnimationStageMarks& marks);
// The strokes the pointer is on, the nearest of them.
[[nodiscard]] const NamedStrokes* StrokesUnder(const std::vector<NamedStrokes>& named, const PixelProjection& view,
                                               const AnimationStageMarks& marks, Vec2d pointer);
