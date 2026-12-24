#pragma once

#include <math/geometry/3d/ApertureFrame.h>
#include <math/spatial/TriangleBvh.h>

#include <span>
#include <vector>

// Those of the partings that shut what they stand in: along each of their edges there is something solid, or
// the next leaf, within `reach`. One left ajar, or beside its doorway, shuts nothing. Each comes back wide
// enough to reach the air between it and what is around it.
[[nodiscard]] std::vector<ApertureFrame> FindShutPartings(std::span<const ApertureFrame> partings,
                                                          const TriangleBvh& geometry, float reach);
