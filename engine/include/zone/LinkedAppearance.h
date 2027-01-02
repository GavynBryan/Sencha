#pragma once

#include <math/Vec.h>
#include <zone/ResolvedLinks.h>

#include <span>

// Where somebody at `from` faces to face `place`: the place itself, or where it appears through an opening they can see
// into, whichever is nearer. One opening deep. What stands in the way is not asked.
[[nodiscard]] Vec3d WherePlaceAppears(std::span<const ResolvedLink> links, const Vec3d& from, const Vec3d& place);
