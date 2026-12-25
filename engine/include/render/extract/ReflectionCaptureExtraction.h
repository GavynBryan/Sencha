#pragma once

#include <ecs/Query.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <render/ReflectionCaptureFrame.h>
#include <render/ReflectionVolumeComponent.h>
#include <render/VolumePrecedence.h>
#include <render/extract/RenderExtractionSystem.h>
#include <render/extract/StillLights.h>
#include <world/transform/TransformComponents.h>

#include <cstdint>
#include <optional>
#include <vector>

class ProbeVolumeSet;
class ShadowResidency;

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

// Finds the volumes of the frame, moves the schedule of their pictures on, and extracts the faces it asks for.
// Needs no device. docs/renderer/reflections.md, "What a picture shows".
class ReflectionCaptureExtraction
{
public:
    void Extract(const ReflectionCaptureInputs& inputs, ReflectionCaptureFrame& frame);

    // Gives a view of `partitions` those of the volumes last extracted that stand there and have a picture, in
    // order of precedence, and says whether it may reflect one now or soon.
    void AppendPictured(const StoragePartitionSet& partitions, const ReflectionCaptureSchedule& schedule,
                        ViewDrawn view, RenderLightSet& lights) const;

private:
    struct ListedVolume
    {
        PlacedReflectionVolume Placed;
        VolumePrecedence Precedence;
        StoragePartitionId Partition;
    };

    void ListVolumes(const World& world, const StoragePartitionSet& partitions);
    // The faces are lit by the lights gathered here.
    [[nodiscard]] ReflectedSurroundings GatherSurroundings(const ReflectionCaptureInputs& inputs);
    void ExtractFace(const ReflectionCaptureInputs& inputs, const PlacedReflectionVolume& volume, std::uint32_t face,
                     RenderViewFrame& view);

    const World* LastWorld = nullptr;
    std::optional<Query<Read<WorldTransform>, Read<ReflectionVolumeComponent>>> VolumeQuery;
    // In order of precedence.
    std::vector<ListedVolume> Listed;
    bool TakesPictures = false;
    std::vector<PlacedReflectionVolume> Placed;
    std::vector<ReflectedZone> Zones;
    StillLights Lights;
    RenderExtractionSystem Meshes;
};
