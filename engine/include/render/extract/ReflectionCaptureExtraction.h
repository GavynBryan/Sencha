#pragma once

#include <ecs/CachedQuery.h>
#include <ecs/Query.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <render/extract/LightWalk.h>
#include <render/extract/ReflectionCapturePlanner.h>
#include <render/extract/RenderExtractionSystem.h>
#include <world/transform/TransformComponents.h>

#include <cstdint>
#include <vector>

class ProbeVolumeSet;

struct ReflectionCaptureInputs
{
    const World& Entities;
    const StoragePartitionSet& Visible;
    RenderExtractCaches Caches;
    // Extracted already: pictures are lit by its settings and probe volumes, and taken nearest its eye first.
    const RenderViewFrame& Main;
    // The frame's slots given out already.
    const ShadowResidency& Shadows;
    const ProbeVolumeSet* Probes = nullptr;
    std::uint32_t FacesPerFrame = 1;
    float Seconds = 0.0f;
};

// Finds in a running world what the pictures of its rooms are planned from: the volumes, the lights and meshes that
// stand still, and the zones in sight. A world without volumes is walked for nothing else.
class ReflectionCaptureExtraction
{
public:
    void Extract(const ReflectionCaptureInputs& inputs, ReflectionCaptureFrame& frame);

    [[nodiscard]] const ReflectionCapturePlanner& Planner() const { return Pictures; }

private:
    void ListVolumes(const World& world, const StoragePartitionSet& partitions);
    void GatherStillLights(const World& world, const StoragePartitionSet& partitions, float shadowSoftness);

    ReflectionCapturePlanner Pictures;
    CachedQuery<Query<Read<WorldTransform>, Read<ReflectionVolumeComponent>>> Volumes;
    LightWalk Walk;
    std::vector<ForwardLightCandidate> Lights;
    std::vector<ReflectedPart> Zones;
    RenderExtractionSystem Meshes;
};
