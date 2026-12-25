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

// Those of the document that are walls to sound for good, in the order the scene lists them. What is left out, and
// why: docs/audio/acoustic-bake.md, "In a level's cook".
[[nodiscard]] std::vector<UnmovingCollider> CollectUnmovingColliders(const EditorDocument& document);
