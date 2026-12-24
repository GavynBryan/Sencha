#pragma once

#include <math/Vec.h>
#include <math/geometry/3d/AimAngles.h>

struct MovementIntent;

// Points an intent where `move` pushes along an aim: x to its right and y ahead, held to a length
// of one. The yaw alone turns the wish, and the pitch becomes its rise. Both are in the character's gravity frame.
void SteerAlong(MovementIntent& intent, const AimAngles& aim, const Vec2d& move);
