#pragma once

#include <math/Vec.h>
#include <spatial/acoustic/AcousticLoss.h>
#include <spatial/acoustic/AcousticWay.h>

// How sound goes through one way, as seen from before it. Docs: docs/audio/acoustic-query.md, "Behind a world link".
struct WayCrossing
{
    Vec3d Position;  // in the opening, or on the edge of a link that it comes round
    Vec3d Heading = Vec3d::Zero();  // on reaching Position
    float MetresTo = 0.0f;    // from the first position to where it turns
    float MetresFrom = 0.0f;  // and on to the other
    float Turn = 0.0f;    // 1 - cos of the angle it turns by, for each turn it takes
};

// `heading` is how sound came to `from`, which counts when that is in the opening already.
[[nodiscard]] WayCrossing CrossWay(const AcousticWay& way, const Vec3d& from, const Vec3d& to, const Vec3d& heading);

// What turning costs in an opening of so many square metres.
[[nodiscard]] AcousticLoss TurnLoss(float turn, float area);

// How far a route of so many metres seems, for what it loses.
[[nodiscard]] float CostOf(float metres, const AcousticLoss& loss);
