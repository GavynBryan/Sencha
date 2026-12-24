#pragma once

#include "DecalComponent.h"

#include <core/assets/AssetLease.h>
#include <ecs/EntityId.h>
#include <math/geometry/3d/Transform3d.h>
#include <render/Material.h>

#include <cstddef>
#include <span>
#include <string>

class EditorDocument;

// Why the material at `path` cannot be a decal's picture, in a designer's words; empty when it can.
[[nodiscard]] std::string WhyNotADecal(const std::string& path, const EditorDocument& document);

// A decal as it starts on `entity`, or on none yet, at `toWorld`: over every decal it overlaps.
[[nodiscard]] Decal NewDecalAt(const EditorDocument& document, EntityId entity, MaterialHandle material,
                               const Transform3f& toWorld);

// Writes over `component`'s bytes the decal that a placement at `toWorld` starts with, and returns the hold on its
// material that keeps it loaded until an entity carries the decal.
[[nodiscard]] AssetLease StartPlacedDecal(const EditorDocument& document, const std::string& materialPath,
                                          const Transform3f& toWorld, std::span<std::byte> component);
