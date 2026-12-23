#pragma once

#include "MemoryContent.h"

#include <assets/probes/ProbeVolumeFormat.h>
#include <core/assets/AssetId.h>
#include <core/assets/AssetRecord.h>
#include <core/assets/AssetRef.h>
#include <navigation/NavigationFile.h>
#include <physics/CollisionFile.h>
#include <spatial/acoustic/AcousticZoneFile.h>
#include <world/scene/SmapFormat.h>

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

// The files cooked beside a scene, the smallest each decoder takes. Their contents are only marks to
// tell one file from another: the collision's shape is not one Jolt restores.

[[nodiscard]] inline std::vector<std::byte> CollisionFileOf(std::byte mark)
{
    return EncodeCollisionFile(std::vector<std::byte>{ mark });
}

[[nodiscard]] inline ProbeVolumeRecord ProbeVolumeOf(std::int32_t priority, float cellSize = 1.0f,
                                                     std::uint32_t stableIndex = 0)
{
    ProbeVolumeRecord volume;
    volume.Grid.CellSize = cellSize;
    volume.Grid.DimsX = volume.Grid.DimsY = volume.Grid.DimsZ = 2;
    volume.Priority = priority;
    volume.StableIndex = stableIndex;
    volume.ShHalf.resize(volume.Grid.PointCount() * kProbeShChannels * kProbeShCoefficients);
    return volume;
}

[[nodiscard]] inline std::vector<std::byte> ProbeFileOf(std::vector<ProbeVolumeRecord> volumes)
{
    return EncodeProbeVolumeFile(ProbeVolumeFile{ std::move(volumes) });
}

[[nodiscard]] inline std::vector<std::byte> NavigationFileOf(std::string profile)
{
    NavigationFile file;
    file.Profiles.push_back(NavProfileRecord{ .Name = std::move(profile), .Build = {}, .Tiles = {} });
    return EncodeNavigationFile(file);
}

// Two metres of open air, one node, over one triangle made of `surface`.
[[nodiscard]] inline AcousticZoneFile AcousticsOver(std::string surface)
{
    const Aabb3d bounds({ 0.0f, 0.0f, 0.0f }, { 2.0f, 2.0f, 2.0f });
    AcousticZoneFile file{ .Zone = {}, .SurfaceNames = { "", std::move(surface) } };
    file.Zone.Cells = AcousticCells{ .Lattice = { .Zone = bounds, .Step = 2.0f, .Levels = 0 },
                                     .Cells = { AcousticCell(AcousticCellKind::Clear, 0) },
                                     .FirstAirPoint = { 0 },
                                     .AirPoints = {} };
    file.Zone.Nodes.push_back({ .Centre = bounds.Center(), .Bounds = bounds });
    file.Zone.Surfaces.Build({ Triangle3d{ { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 2.0f }, { 2.0f, 0.0f, 0.0f } } });
    file.Zone.OwnSurfaceCount = 1;
    file.Zone.SurfaceMaterials = { 1 };
    return file;
}

[[nodiscard]] inline AssetRef RefByPath(AssetType type, std::string path)
{
    const AssetId id = AssetIdOfPath(path);
    return AssetRef{ .Type = type, .Path = std::move(path), .Id = id };
}

// How a scene names them, by paths under asset://levels/hall/.
[[nodiscard]] inline SmapSidecars HallSidecars()
{
    return SmapSidecars{
        .Collision = SmapCollision{ .Shape = RefByPath(AssetType::Collision, "asset://levels/hall/collision.scol"),
                                    .Origin = Vec3d(1.0f, 0.0f, 0.0f) },
        .Probes = RefByPath(AssetType::ProbeVolume, "asset://levels/hall/probes.sprobe"),
        .Navigation = RefByPath(AssetType::Navigation, "asset://levels/hall/navigation.snav"),
        .Acoustics = RefByPath(AssetType::Acoustics, "asset://levels/hall/acoustics.sacoustic"),
    };
}

[[nodiscard]] inline AssetRecord InMemory(const AssetRef& ref, std::vector<std::byte> bytes, ContentMountId mount = {})
{
    return AssetRecord{
        .Type = ref.Type,
        .SourceKind = AssetSourceKind::File,
        .Path = ref.Path,
        .Content = MemoryContent(std::move(bytes)),
        .Id = ref.Id,
        .Mount = mount,
    };
}
