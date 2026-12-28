#pragma once

#include "authoring/AnatomyNames.h"

#include <math/Vec.h>
#include <math/geometry/3d/SwingTwist.h>
#include <math/geometry/3d/WireShapes.h>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

class PixelProjection;
struct AnatomyPart;
struct AnimationStageMarks;
struct PlacedJoint;
struct PosedMoments;
struct UsedBend;

// In metres: as long as the limb, held between sizes that can still be read on screen.
[[nodiscard]] float ShownLimbLength(const PlacedJoint& joint, const PixelProjection& view);
// Where a cone's twist is shown: round the limb, half way along it and just outside its shape.
[[nodiscard]] WireCircle TwistCircleOf(const PlacedJoint& joint, const PixelProjection& view);

// The knobs of a joint: a cone's two widths, and the edges of a turn about its axis.
enum class JointKnob
{
    Lean,
    LeanAcross,
    Turn,
};

// Some of AnimationStageMarks::Strokes, and what they show.
struct NamedStrokes
{
    std::string Says;
    std::size_t First = 0;
    std::size_t End = 0;
    bool Warns = false;
};

// One part's joint as it is to be drawn.
struct JointShown
{
    const PlacedJoint& Joint;
    const AnatomyPart& Part;
    const UsedBend& Used;
    const PosedMoments& Moments;
    LeanNames Leans;
    // The knob pointed at or dragged: then only what it changes is drawn.
    std::optional<JointKnob> Pointed;
};

// What a part's joint allows, how much of it the clips use, and where the part is in it now.
[[nodiscard]] std::vector<NamedStrokes> DrawJoint(const JointShown& shown, const PixelProjection& view,
                                                  AnimationStageMarks& marks);
// The strokes the pointer is on, the nearest of them.
[[nodiscard]] const NamedStrokes* StrokesUnder(const std::vector<NamedStrokes>& named, const PixelProjection& view,
                                               const AnimationStageMarks& marks, Vec2d pointer);
