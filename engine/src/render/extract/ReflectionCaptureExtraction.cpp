#include <render/extract/ReflectionCaptureExtraction.h>

#include <render/ProbeVolumeSet.h>
#include <render/ReflectedContent.h>
#include <render/ReflectionFaceCamera.h>
#include <render/ShadowResidency.h>
#include <zone/WorldPartitionManifest.h>
#include <zone/ZonePlacement.h>

#include <algorithm>

namespace
{
// Nothing for a scene level, which has no zones.
void CollectReflectedZones(const World& world, const StoragePartitionSet& partitions, std::vector<ReflectedZone>& out)
{
    out.clear();
    const ZonePlacement* placement = world.TryGetResource<ZonePlacement>();
    if (placement == nullptr || !placement->ZoneHeldIn)
        return;
    for (const StoragePartitionId partition : partitions.Members())
        if (const ZoneHeader* zone = placement->ZoneHeldIn(partition))
            out.push_back(ReflectedZone{ .Id = zone->Id, .Bounds = zone->Bounds });
}
} // namespace

void ReflectionCaptureExtraction::Extract(const ReflectionCaptureInputs& inputs, ReflectionCaptureFrame& frame)
{
    TakesPictures = inputs.FacesPerFrame != 0;
    ListVolumes(inputs.Entities, inputs.Visible);
    if (!Listed.empty())
    {
        const ReflectedSurroundings surroundings = GatherSurroundings(inputs);
        for (ListedVolume& volume : Listed)
            volume.Placed.Content =
                HashReflectedContent(volume.Placed.Box, volume.Placed.CapturePoint, surroundings);
    }

    Placed.clear();
    for (const ListedVolume& volume : Listed)
        Placed.push_back(volume.Placed);
    frame.Schedule.Update({ .Volumes = Placed,
                            .Eye = inputs.Main.Camera.Position,
                            .FaceBudget = inputs.FacesPerFrame,
                            .Seconds = inputs.Seconds });

    const std::optional<ReflectionCaptureJob>& job = frame.Schedule.Job();
    if (!job)
        return;
    for (std::uint32_t index = 0; index < job->FaceCount; ++index)
        ExtractFace(inputs, job->Volume, job->FirstFace + index, frame.AddFace());
}

void ReflectionCaptureExtraction::ListVolumes(const World& world, const StoragePartitionSet& partitions)
{
    Listed.clear();
    if (!world.IsRegistered<WorldTransform>() || !world.IsRegistered<ReflectionVolumeComponent>())
        return;
    if (LastWorld != &world || !VolumeQuery.has_value())
    {
        VolumeQuery.emplace(world);
        LastWorld = &world;
    }
    VolumeQuery->ForEachChunkIn(partitions, [&](auto& chunk) {
        const auto transforms = chunk.template Read<WorldTransform>();
        const auto volumes = chunk.template Read<ReflectionVolumeComponent>();
        for (std::uint32_t row = 0; row < chunk.Count(); ++row)
        {
            const EntityId entity = chunk.Entity(row);
            const Vec3d centre = transforms[row].Value.Position;
            const Aabb3d box = Aabb3d::FromCenterHalfExtent(centre, volumes[row].HalfExtents);
            if (!box.IsValid())
                continue;
            const Vec3d size = box.Size();
            Listed.push_back(ListedVolume{
                .Placed = { .Key = { .Entity = entity }, .Box = box, .CapturePoint = centre + volumes[row].CaptureOffset },
                .Precedence = { .Priority = volumes[row].Priority,
                                .CubicMetres = size.X * size.Y * size.Z,
                                .StableIndex = entity.Index },
                .Partition = chunk.Partition(),
            });
        }
    });
    std::ranges::sort(Listed, [](const ListedVolume& a, const ListedVolume& b) {
        return a.Precedence.GoesBefore(b.Precedence);
    });
}

ReflectedSurroundings ReflectionCaptureExtraction::GatherSurroundings(const ReflectionCaptureInputs& inputs)
{
    Lights.Gather(inputs.Entities, inputs.Visible, inputs.Shadows, inputs.Main.Lights.ShadowSoftness);
    CollectReflectedZones(inputs.Entities, inputs.Visible, Zones);
    return ReflectedSurroundings{ .Lights = Lights.Gathered(), .Zones = Zones, .Settings = inputs.Main.Lights };
}

void ReflectionCaptureExtraction::ExtractFace(const ReflectionCaptureInputs& inputs,
                                              const PlacedReflectionVolume& volume, std::uint32_t face,
                                              RenderViewFrame& view)
{
    view.Camera = ReflectionFaceCamera(volume.CapturePoint, face);
    view.DirectionProjection = view.Camera.Projection;
    Meshes.ExtractStill(inputs.Entities, inputs.Visible, inputs.Caches, view.Camera, view.Queue);
    view.Queue.Sort();

    // The main view's settings. Select empties it of the main view's lights and volumes.
    view.Lights = inputs.Main.Lights;
#ifdef SENCHA_ENABLE_RENDER_PROFILING
    view.Lights.DebugView = RenderDebugView::None;
#endif
    Lights.Select(view.Camera, volume.Box, view.Lights);
    inputs.Shadows.CopySlotRecords(view.Lights);
    if (inputs.Probes != nullptr)
        inputs.Probes->AppendActive(inputs.Visible, view.Lights);
}

void ReflectionCaptureExtraction::AppendPictured(const StoragePartitionSet& partitions,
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
