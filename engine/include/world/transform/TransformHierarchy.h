#pragma once

#include <ecs/EntityId.h>

#include <span>
#include <vector>

class World;

// `root` followed by every entity below it through Parent, depth first. Scans
// every Parent in the World: for a one-off structural move, not for a frame loop.
[[nodiscard]] std::vector<EntityId> RootAndDescendants(const World& world, EntityId root);
// Appends every live descendant of `roots` through Parent, nearest first. One
// scan of Parent per call, so callers batch their roots.
void AppendDescendants(const World& world, std::span<const EntityId> roots, std::vector<EntityId>& out);

// A child's storage partition is its parent's: registers the partition follower
// that moves descendants with a root. Idempotent.
void InstallParentFollower(World& world);
