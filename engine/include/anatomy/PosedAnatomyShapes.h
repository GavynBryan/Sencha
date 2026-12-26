#pragma once

#include <math/Mat.h>
#include <math/Vec.h>
#include <math/geometry/3d/Transform3d.h>

#include <span>
#include <vector>

struct AnatomyBinding;
struct SkeletonData;

// A posed joint as the parts on it are written: in metres, `unitsPerMetre` its own of UnitsPerMetreOf.
[[nodiscard]] Transform3f JointInMetres(const Mat4& joint, const Vec3d& unitsPerMetre);

// Fills `places` with where each of the binding's shapes is in the space of an entity of that scale, and `joints` with
// each joint in the entity's space before that scale. `pose` has every joint from its parent. Reuses both storages.
void PlaceAnatomyShapes(const AnatomyBinding& anatomy, const SkeletonData& skeleton, std::span<const Transform3f> pose,
                        const Vec3d& scale, std::vector<Mat4>& joints, std::vector<Transform3f>& places);
