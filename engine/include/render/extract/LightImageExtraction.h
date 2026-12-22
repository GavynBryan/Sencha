#pragma once

#include <ecs/StoragePartitionSet.h>
#include <render/LightImageSelection.h>
#include <render/extract/LightWalk.h>

#include <optional>
#include <span>
#include <vector>

class World;
struct ResolvedLink;

// Gathers, once a frame, every light whose light passes an active link that carries live
// light: one walk of the lights of each visible zone light leaves by.
// docs/renderer/linked-lights.md, "Gathering".
class LightImageExtraction
{
public:
    // With `shadowSoftness`, the renderer's, images of lights that cast live shadows ask for theirs.
    [[nodiscard]] std::span<const LightImageCandidate> Gather(const World& world, const StoragePartitionSet& visible,
                                                              std::span<const ResolvedLink> active,
                                                              std::optional<float> shadowSoftness = std::nullopt);

private:
    void FindWays(const World& world, const StoragePartitionSet& visible, std::span<const ResolvedLink> active);
    void Carry(EntityId entity, const GpuLight& light, const std::optional<LightShadowSettings>& shadow,
               std::span<const LightImageWay> ways);
    void GatherFrom(const World& world, StoragePartitionId source, std::span<const LightImageWay> ways,
                    std::optional<float> shadowSoftness);

    // In source partition order.
    std::vector<LightImageWay> Ways;
    std::vector<LightImageCandidate> Candidates;
    LightWalk Walk;
    StoragePartitionSet Source;
};

[[nodiscard]] bool AnyLinkCarriesLiveLight(std::span<const ResolvedLink> active);
