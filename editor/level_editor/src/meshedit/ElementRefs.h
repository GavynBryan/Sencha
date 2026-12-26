#pragma once

#include "MeshElementKind.h"

#include "brush/BrushMesh.h"
#include "selection/SelectableRef.h"

#include <math/geometry/3d/Transform3d.h>

#include <vector>

// Every element of `kind` in one brush. MeshElementKind::Object is the entity itself.
[[nodiscard]] std::vector<SelectableRef> RefsToAllElements(const BrushMesh& mesh, const Transform3f& transform,
                                                           RegistryId registry, EntityId entity,
                                                           MeshElementKind kind);
