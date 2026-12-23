#pragma once

#include <math/Vec.h>
#include <spatial/acoustic/AcousticLoss.h>
#include <spatial/acoustic/AcousticWay.h>

// Where sound comes from and goes to through a way, both as seen from before it.
struct WayEnds
{
    Vec3d From;
    Vec3d To;
    Vec3d Heading = Vec3d::Zero();  // on reaching From, which counts when that is in the opening already
    float MetresBefore = 0.0f;      // gone on reaching From
    bool IsLast = false;            // whether it is heard at To, and does not go on through another opening
};

// How sound goes through one way. Docs: docs/audio/acoustic-query.md, "Behind a world link".
struct WayCrossing
{
    Vec3d Position;  // in the opening, or on the edge of a link that it comes round
    Vec3d Heading = Vec3d::Zero();  // on reaching Position
    float MetresTo = 0.0f;    // from where the route begins to the opening
    float MetresFrom = 0.0f;  // and on to the other end
    AcousticLoss Loss = {};   // for all its turns
};

[[nodiscard]] WayCrossing CrossWay(const AcousticWay& way, const WayEnds& ends);

// How far a route of so many metres seems, for what it loses.
[[nodiscard]] float CostOf(float metres, const AcousticLoss& loss);
