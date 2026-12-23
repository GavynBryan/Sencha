#pragma once

#include "MemoryContent.h"

#include <assets/probes/ProbeVolumeFormat.h>
#include <core/assets/AssetId.h>
#include <core/assets/AssetRecord.h>
#include <core/assets/AssetRef.h>
#include <navigation/NavigationFile.h>
#include <physics/CollisionFile.h>
#include <world/scene/SmapFormat.h>

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

// The three files cooked beside a scene, the smallest each decoder takes. Their contents are only marks to
// tell one file from another: the collision's shape is not one Jolt restores.

[[nodiscard]] inline std::vector<std::byte> CollisionFileOf(std::byte mark)
{
    return EncodeCollisionFile(std::vector<std::byte>{ mark });
}

[[nodiscard]] inline std::vector<std::byte> ProbeFileOf(std::int32_t priority, std::size_t volumes = 1)
{
    ProbeVolumeRecord volume;
    volume.Grid.CellSize = 1.0f;
    volume.Grid.DimsX = volume.Grid.DimsY = volume.Grid.DimsZ = 2;
    volume.Priority = priority;
    volume.ShHalf.resize(volume.Grid.PointCount() * kProbeShChannels * kProbeShCoefficients);
    return EncodeProbeVolumeFile(ProbeVolumeFile{ std::vector(volumes, volume) });
}

[[nodiscard]] inline std::vector<std::byte> NavigationFileOf(std::string profile)
{
    NavigationFile file;
    file.Profiles.push_back(NavProfileRecord{ .Name = std::move(profile), .Build = {}, .Tiles = {} });
    return EncodeNavigationFile(file);
}

[[nodiscard]] inline AssetRef RefByPath(AssetType type, std::string path)
{
    const AssetId id = AssetIdOfPath(path);
    return AssetRef{ .Type = type, .Path = std::move(path), .Id = id };
}

// How a scene names the three, by paths under asset://levels/hall/.
[[nodiscard]] inline SmapSidecars HallSidecars()
{
    return SmapSidecars{
        .Collision = SmapCollision{ .Shape = RefByPath(AssetType::Collision, "asset://levels/hall/collision.scol"),
                                    .Origin = Vec3d(1.0f, 0.0f, 0.0f) },
        .Probes = RefByPath(AssetType::ProbeVolume, "asset://levels/hall/probes.sprobe"),
        .Navigation = RefByPath(AssetType::Navigation, "asset://levels/hall/navigation.snav"),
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
