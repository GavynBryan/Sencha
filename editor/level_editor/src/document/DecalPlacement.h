#pragma once

#include <ecs/EntityId.h>
#include <math/geometry/3d/Transform3d.h>
#include <render/DecalClip.h>
#include <render/Material.h>

#include <cstdint>
#include <optional>
#include <vector>

class EditorDocument;
class MaterialCache;
struct Decal;

// A visible decal of a level, for the cook and the solid view alike: docs/renderer/decals.md, "Placed decals".
struct DecalPlacement
{
    EntityId Entity;
    MaterialHandle Material;
    DecalBox Box;
    std::int32_t Order = 0;
    // The placed mesh it hangs from, the one thing it lies on. Without one it lies on all that stands still.
    EntityId OnlyOnMesh;
    bool MovedByPhysics = false;

    friend bool operator==(const DecalPlacement&, const DecalPlacement&) = default;
};

// Why a decal is laid on nothing before any surface is looked at.
enum class DecalFault : std::uint8_t
{
    None,
    NoMaterial,
    MaterialUnreadable,
    MaterialNotADecal,
    EmptyBox,
    MovesWithoutAMesh,
};

// `decal` on `entity`, standing at `toWorld`.
[[nodiscard]] DecalPlacement DecalPlacementOf(const EditorDocument& document, EntityId entity, const Decal& decal,
                                              const Transform3f& toWorld);

// `decal` on nothing yet, as it will be at `toWorld` once its entity is a child of `parent`, or of none.
[[nodiscard]] DecalPlacement DecalPlacementUnder(const EditorDocument& document, EntityId parent, const Decal& decal,
                                                 const Transform3f& toWorld);

// What a decal put on `landedOn` must be a child of to lie there: that thing where physics moves it, else none.
[[nodiscard]] EntityId DecalParentOn(const EditorDocument& document, EntityId landedOn);

// In document order.
[[nodiscard]] std::vector<DecalPlacement> VisibleDecalsOf(const EditorDocument& document);

// `material` is the alpha mode of the decal's material, empty when that cannot be read.
[[nodiscard]] DecalFault FaultOf(const DecalPlacement& decal, std::optional<MaterialAlphaMode> material);

// FaultOf by the material as `materials` has it loaded, which is how a view judges a decal.
[[nodiscard]] DecalFault FaultInView(const DecalPlacement& decal, const MaterialCache& materials);

// Whether physics moves the entity or anything it hangs from.
[[nodiscard]] bool IsMovedByPhysics(const EditorDocument& document, EntityId entity);
