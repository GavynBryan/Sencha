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
struct UsedBend;

// Where the twist of a cone is laid out, in design pixels: a dial past the cone's dome, along its axis.
inline constexpr float kTwistDialAlongDp = 128.0f;
inline constexpr float kTwistDialDp = 28.0f;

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
                                                  const UsedBend& used, const PosedMoments& moments, const PixelProjection& view,
                                                  AnimationStageMarks& marks);
// The strokes the pointer is on, the nearest of them.
[[nodiscard]] const NamedStrokes* StrokesUnder(const std::vector<NamedStrokes>& named, const PixelProjection& view,
                                               const AnimationStageMarks& marks, Vec2d pointer);
