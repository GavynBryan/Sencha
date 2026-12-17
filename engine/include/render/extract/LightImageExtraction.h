#pragma once

#include <ecs/Query.h>
#include <ecs/StoragePartitionSet.h>
#include <render/LightImageSelection.h>
#include <render/PointLightComponent.h>
#include <render/SpotLightComponent.h>
#include <world/transform/TransformComponents.h>
#include <zone/DisplacedEntities.h>

#include <optional>
#include <span>
#include <vector>

class World;
struct ResolvedLink;

// Gathers, once a frame, every light whose light passes an active link: one walk of the
// lights of each visible zone light leaves by. docs/renderer/linked-lights.md, "Gathering".
class LightImageExtraction
{
public:
    [[nodiscard]] std::span<const LightImageCandidate> Gather(const World& world, const StoragePartitionSet& visible,
                                                              std::span<const ResolvedLink> active);

private:
    void FindWays(const World& world, const StoragePartitionSet& visible, std::span<const ResolvedLink> active);
    void GatherFrom(const World& world, StoragePartitionId source, std::span<const LightImageWay> ways);

    // In source partition order.
    std::vector<LightImageWay> Ways;
    std::vector<LightImageCandidate> Candidates;
    const World* LastWorld = nullptr;
    std::optional<Query<Read<WorldTransform>, Read<PointLightComponent>>> PointQuery;
    std::optional<Query<Read<WorldTransform>, Read<SpotLightComponent>>> SpotQuery;
    StoragePartitionSet Source;
    DisplacedInView Displaced;
};
