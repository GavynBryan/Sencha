#pragma once

#include "selection/SelectableRef.h"

#include <math/geometry/3d/Aabb3d.h>

#include <optional>
#include <span>

class EditorScene;

// An entity with no shape (a light, an empty) counts as its position. Nothing when nothing selected is in the scene.
[[nodiscard]] std::optional<Aabb3d> SelectionWorldBounds(const EditorScene& scene,
                                                         std::span<const SelectableRef> selection);
