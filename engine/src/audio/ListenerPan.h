#pragma once

#include <math/geometry/3d/Transform3d.h>

// Which side of a listener a sound is on: -1 left, 0 ahead, behind or overhead, 1 right.
// Never quite reaches either end, so no sound leaves one ear with nothing.
[[nodiscard]] float ListenerPan(const Transform3f& listener, const Vec3d& position);
