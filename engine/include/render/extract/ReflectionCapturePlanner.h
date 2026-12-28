#pragma once

#include <ecs/StoragePartitionSet.h>
#include <render/ReflectedContent.h>
#include <render/ReflectionCaptureFrame.h>
#include <render/ReflectionVolumeComponent.h>
#include <render/VolumePrecedence.h>
#include <render/extract/StillLights.h>

#include <cstdint>
#include <functional>
#include <span>
#include <vector>

class ShadowResidency;

// What a host shows in the frame that a picture of a room may hold.
struct ReflectedScene
{
    // Of the lights, those that stand still.
    std::span<const ForwardLightCandidate> Lights;
    std::span<const ReflectedPart> Parts;
    // Of the view the pictures are for. Only its settings and its probe volumes are read.
    const RenderLightSet& Settings;
    // The frame's slots given out already.
    const ShadowResidency& Shadows;
    // Adds what stands still in the face's view to its queue, unsorted, and to its lights the probe volumes it needs.
    std::function<void(RenderViewFrame& face)> AddStill;
};

struct ReflectionCapturePace
{
    // The volumes nearest it are pictured first.
    Vec3d Eye{};
    std::uint32_t FacesPerFrame = 1;
    float Seconds = 0.0f;
};

// From the volumes a host lists each frame, moves the schedule of their pictures on and fills the faces it asks for.
// Needs no device. docs/renderer/reflections.md, "What a picture shows".
class ReflectionCapturePlanner
{
public:
    void ClearVolumes() { Listed.clear(); }
    void AddVolume(RenderEntityKey key, const Vec3d& centre, const ReflectionVolumeComponent& volume,
                   StoragePartitionId partition = StoragePartitionId::Default());
    [[nodiscard]] bool HasVolumes() const { return !Listed.empty(); }

    // Once a frame, after its volumes are added. Without any, the scene is not read.
    void Plan(const ReflectedScene& scene, const ReflectionCapturePace& pace, ReflectionCaptureFrame& frame);

    // Gives a view of `partitions` those of the volumes last planned that stand there and have a picture, in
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

    // The faces are lit by the lights gathered here.
    void HashContents(const ReflectedScene& scene);
    void FillFace(const ReflectedScene& scene, const PlacedReflectionVolume& volume, std::uint32_t face,
                  RenderViewFrame& view);

    // In order of precedence once planned.
    std::vector<ListedVolume> Listed;
    std::vector<PlacedReflectionVolume> Placed;
    StillLights Lights;
    bool TakesPictures = false;
};
