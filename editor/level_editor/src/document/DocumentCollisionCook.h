#pragma once

#include <assets/cook/StaticCollisionGeometry.h>
#include <world/scene/SmapFormat.h>

#include <optional>

struct DocumentCookContext;

// The collision step: bakes everything the document collides as into one blob,
// staged beside the cooked scene, and sets `collision`, to nothing where nothing
// collides. One mesh, because the backend tells a flat seam from an edge
// only within one. Returns false with the context result carrying the error or
// cancellation.
[[nodiscard]] bool CookDocumentCollision(const DocumentCookContext& ctx,
                                         const StaticCollisionGeometry& geometry,
                                         std::optional<SmapCollision>& collision);
