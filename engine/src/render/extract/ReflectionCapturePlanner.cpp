#include <render/extract/ReflectionCapturePlanner.h>

#include <render/ReflectionFaceCamera.h>
#include <render/ShadowResidency.h>

#include <algorithm>

void ReflectionCapturePlanner::AddVolume(RenderEntityKey key, const Vec3d& centre,
                                         const ReflectionVolumeComponent& volume, StoragePartitionId partition)
{
    const Aabb3d box = Aabb3d::FromCenterHalfExtent(centre, volume.HalfExtents);
    if (!box.IsValid())
        return;
    const Vec3d size = box.Size();
    Listed.push_back(ListedVolume{
        .Placed = { .Key = key, .Box = box, .CapturePoint = centre + volume.CaptureOffset },
        .Precedence = { .Priority = volume.Priority,
                        .CubicMetres = size.X * size.Y * size.Z,
                        .StableIndex = key.Entity.Index },
        .Partition = partition,
    });
}

void ReflectionCapturePlanner::Plan(const ReflectedScene& scene, const ReflectionCapturePace& pace,
                                    ReflectionCaptureFrame& frame)
{
    TakesPictures = pace.FacesPerFrame != 0;
    std::ranges::sort(Listed, [](const ListedVolume& a, const ListedVolume& b) {
        return a.Precedence.GoesBefore(b.Precedence);
    });
    if (HasVolumes())
        GatherLightsAndHash(scene);

    Placed.clear();
    for (const ListedVolume& volume : Listed)
        Placed.push_back(volume.Placed);
    frame.Schedule.Update({ .Volumes = Placed,
                            .Eye = pace.Eye,
                            .FaceBudget = pace.FacesPerFrame,
                            .Seconds = pace.Seconds });

    const std::optional<ReflectionCaptureJob>& job = frame.Schedule.Job();
    if (!job)
        return;
    for (std::uint32_t index = 0; index < job->FaceCount; ++index)
        FillFace(scene, job->Volume, job->FirstFace + index, frame.AddFace());
}

void ReflectionCapturePlanner::GatherLightsAndHash(const ReflectedScene& scene)
{
    Lights.Gather(scene.Lights, scene.Shadows);
    const ReflectedSurroundings surroundings{ .Lights = Lights.Gathered(),
                                              .Parts = scene.Parts,
                                              .Settings = scene.Settings };
    for (ListedVolume& volume : Listed)
        volume.Placed.Content = HashReflectedContent(volume.Placed.Box, volume.Placed.CapturePoint, surroundings);
}

void ReflectionCapturePlanner::FillFace(const ReflectedScene& scene, const PlacedReflectionVolume& volume,
                                        std::uint32_t face, RenderViewFrame& view)
{
    view.Camera = ReflectionFaceCamera(volume.CapturePoint, face);
    view.DirectionProjection = view.Camera.Projection;

    // The view's settings. Select empties it of the view's lights and volumes, so AddStill comes after.
    view.Lights = scene.Settings;
#ifdef SENCHA_ENABLE_RENDER_PROFILING
    view.Lights.DebugView = RenderDebugView::None;
#endif
    Lights.Select(view.Camera, volume.Box, view.Lights);
    scene.Shadows.CopySlotRecords(view.Lights);
    scene.AddStill(view);
    view.Queue.Sort();
}

void ReflectionCapturePlanner::AppendPictured(const StoragePartitionSet& partitions,
                                              const ReflectionCaptureSchedule& schedule, ViewDrawn view,
                                              RenderLightSet& lights) const
{
    for (const ListedVolume& volume : Listed)
    {
        if (!partitions.Contains(volume.Partition))
            continue;
        if (TakesPictures)
            lights.NeedsReflectionPipelines = true;
        if (const std::optional<ReflectionCube> cube = schedule.CubeOf(volume.Placed.Key, view))
            (void)lights.AddReflectionVolume(
                MakeGpuReflectionVolume(volume.Placed.Box, cube->CapturePoint, cube->Slot, cube->Weight));
    }
}
