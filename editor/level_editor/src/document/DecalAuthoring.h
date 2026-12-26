#pragma once

#include "document/DecalComponent.h"

#include <core/assets/AssetLease.h>
#include <ecs/EntityId.h>
#include <graphics/RenderExtent.h>
#include <math/geometry/3d/Transform3d.h>
#include <render/Material.h>

#include <cstddef>
#include <span>
#include <string>

class EditorDocument;
struct DecalPlacement;

// Why the material at `path` cannot be a decal's picture, or cannot lie on `landedOn`, in a designer's words; empty
// when it can. None landed on asks about the material alone.
[[nodiscard]] std::string WhyNotADecal(const std::string& path, EntityId landedOn, const EditorDocument& document);

// Metres, in the picture's proportions with the longer side one; one by one where its pixels are not known.
[[nodiscard]] Vec2d DecalSizeFor(RenderExtent picture);

// A decal as it starts at `toWorld` as a child of `parent`, or of none: over every one of `others` it overlaps.
[[nodiscard]] Decal NewDecalAt(const EditorDocument& document, EntityId parent, MaterialHandle material,
                               const Transform3f& toWorld, std::span<const DecalPlacement> others);

// Writes over `component`'s bytes the decal that a placement at `toWorld` starts with, and returns the hold on its
// material that keeps it loaded until an entity carries the decal.
[[nodiscard]] AssetLease InitializePlacedDecal(const EditorDocument& document, const std::string& materialPath,
                                               EntityId parent, const Transform3f& toWorld,
                                               std::span<std::byte> component);
