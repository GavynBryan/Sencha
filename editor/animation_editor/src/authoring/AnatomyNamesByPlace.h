#pragma once

#include <math/geometry/3d/Transform3d.h>

#include <span>
#include <string>
#include <vector>

struct AnatomyFit;
struct BoundFlesh;
struct SkeletonData;

// What each bone's part is called by where it is in the body: what stands up the middle is a trunk, and the pairs
// that hang from it are legs if they reach the ground, and arms if not. Empty for a bone with no part in the fit.
[[nodiscard]] std::vector<std::string> NamesByPlace(const AnatomyFit& fit, const BoundFlesh& flesh,
                                                    const SkeletonData& skeleton, std::span<const Transform3f> bound);
