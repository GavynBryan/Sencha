#pragma once

#include <math/Vec.h>

#include <string>
#include <vector>

class EditorDocument;

// A placed collider that never moves, in world space: every three corners are one triangle.
struct UnmovingCollider
{
    std::vector<Vec3d> Corners;
    std::string Surface; // the gameplay tag its collider names, or empty
};

// Those of the document that are walls to sound for good, in the order the scene lists them. Left out are sensors,
// what a RigidBody or character moves, what hangs on such a thing, a SoundBlocker, which is measured where it stands
// at the time, and anything too small for sound to notice. A brush is no placed collider.
[[nodiscard]] std::vector<UnmovingCollider> CollectUnmovingColliders(const EditorDocument& document);
