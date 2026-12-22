#pragma once

#include <assets/cook/StaticCollisionGeometry.h>
#include <world/scene/SmapFormat.h>

#include <filesystem>
#include <optional>

struct CookedSourceEntry;
struct DocumentCookContext;
struct DocumentCookRequest;

// The collision step: bakes everything the document collides as into one blob,
// staged beside the cooked scene, and sets `collision`, to nothing where nothing
// collides. One mesh, because the backend tells a flat seam from an edge
// only within one. Returns false with the context result carrying the error or
// cancellation.
[[nodiscard]] bool CookDocumentCollision(const DocumentCookContext& ctx,
                                         const StaticCollisionGeometry& geometry,
                                         std::optional<SmapCollision>& collision);

// Whether this cook bakes collision. Where it does not, `collision` is set to
// what the scene already published, or left empty by a profile that withdraws it.
// A published one this build cannot read is baked again.
[[nodiscard]] bool NeedsCollisionBake(const DocumentCookRequest& request,
                                      const std::filesystem::path& cookedScene,
                                      const std::filesystem::path& assetsRoot,
                                      const CookedSourceEntry* published,
                                      std::optional<SmapCollision>& collision);
