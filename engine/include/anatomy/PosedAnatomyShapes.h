#pragma once

#include <math/Mat.h>
#include <math/Vec.h>
#include <math/geometry/3d/Transform3d.h>

#include <span>
#include <vector>

struct AnatomyBinding;
struct SkeletonData;

// Where each of the binding's shapes is, from an entity of that scale. `pose` has every joint from its parent.
// `joints` is left with them from the entity, unscaled. Both keep their storage for the next call.
void PlaceAnatomyShapes(const AnatomyBinding& anatomy, const SkeletonData& skeleton, std::span<const Transform3f> pose,
                        const Vec3d& scale, std::vector<Mat4>& joints, std::vector<Transform3f>& places);
