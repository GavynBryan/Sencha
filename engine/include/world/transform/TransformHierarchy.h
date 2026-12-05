#pragma once

#include <ecs/EntityId.h>

#include <span>
#include <vector>

class World;

// `roots` as given, then every entity below them through Parent, nearest first.
// One scan of every Parent per call, so a caller with several roots passes them
// together; not for a frame loop.
[[nodiscard]] std::vector<EntityId> RootAndDescendants(const World& world, std::span<const EntityId> roots);

// A child's storage partition is its parent's: registers the partition follower
// that moves descendants with a root. Idempotent.
void InstallParentFollower(World& world);
