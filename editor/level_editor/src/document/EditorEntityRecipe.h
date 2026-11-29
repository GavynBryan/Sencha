#pragma once

#include "document/EntitySnapshot.h"

#include "selection/SelectableRef.h"

#include <math/Vec.h>
#include <math/geometry/3d/Transform3d.h>
#include <zone/WorldConnectionComponents.h>
#include <zone/WorldPartitionIds.h>

#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>

class EditorScene;
class WorldDocument;

// An entity copied outside the batch being remapped, by the identity its copy
// takes: a link copied with its apertures names the copies.
struct CopiedIdentity
{
    PersistentEntityId Source;
    PersistentEntityId Copy;
};

// Mints fresh persistent identities in a duplication batch and remaps references
// between members of that batch, and to the `copied` entities. It runs once
// when snapshots are first captured; load, paste, restore, and redo never
// re-run creation defaults.
void RemapWorldConnectionDuplicateSnapshots(
    WorldDocument& world, std::vector<EntitySnapshot>& snapshots,
    std::span<const CopiedIdentity> copied = {});

// Why copying `sources`, each with its branch, is refused, or nothing when it
// may go ahead. Every duplicate route asks before it copies anything.
[[nodiscard]] std::optional<std::string> WorldConnectionCopyRefusal(const EditorScene& scene,
                                                                    std::span<const EntityId> sources);

// A new aperture or link, named and identified up front for the same reason.
[[nodiscard]] EntitySnapshot LinkApertureSnapshot(WorldDocument& world, const Transform3f& frame,
                                                  Vec2d halfExtents, PersistentEntityId identity,
                                                  std::string_view name);
[[nodiscard]] EntitySnapshot WorldLinkSnapshot(WorldDocument& world, const WorldLink& link,
                                               PersistentEntityId identity, std::string_view name);

struct EditorCreateContext
{
    WorldDocument* World = nullptr;
    ZoneId ActiveZone{};
    GraphId ActiveGraph{};
    Vec3d PlacementPoint{};
    Vec3d PlacementNormal = Vec3d::Forward();
    std::span<const SelectableRef> Selection{};
};

class IEditorEntityRecipe
{
public:
    virtual ~IEditorEntityRecipe() = default;
    [[nodiscard]] virtual EntitySnapshot Build(const EditorCreateContext& context) const = 0;
};

class EditorEntityRecipeRegistry
{
public:
    bool Register(std::string name, std::unique_ptr<IEditorEntityRecipe> recipe);
    [[nodiscard]] const IEditorEntityRecipe* Find(std::string_view name) const;

private:
    std::unordered_map<std::string, std::unique_ptr<IEditorEntityRecipe>> Recipes;
};

class WorldDockRecipe final : public IEditorEntityRecipe
{
public:
    [[nodiscard]] EntitySnapshot Build(const EditorCreateContext& context) const override;
};

class WorldLinkRecipe final : public IEditorEntityRecipe
{
public:
    explicit WorldLinkRecipe(ZoneId zoneB,
                             uint8_t directions = DockDirectionBoth)
        : ZoneB(zoneB)
        , Directions(directions)
    {
    }

    [[nodiscard]] EntitySnapshot Build(const EditorCreateContext& context) const override;

private:
    ZoneId ZoneB;
    uint8_t Directions = DockDirectionBoth;
};
