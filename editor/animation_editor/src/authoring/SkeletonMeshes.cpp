#include "authoring/SkeletonMeshes.h"

#include <assets/skinned_mesh/SkinnedMeshData.h>
#include <assets/static_mesh/MeshLoader.h>
#include <core/assets/AssetContent.h>
#include <core/assets/AssetRegistry.h>

#include <algorithm>
#include <optional>
#include <string_view>
#include <vector>

namespace
{
std::size_t CommonStart(std::string_view a, std::string_view b)
{
    return static_cast<std::size_t>(std::ranges::mismatch(a, b).in1 - a.begin());
}

std::optional<BoundFlesh> FleshOnSkeleton(const AssetRegistry& registry, const std::string& mesh,
                                          const std::string& skeletonPath)
{
    const AssetRecord* record = registry.FindByPath(mesh);
    std::vector<std::byte> bytes;
    std::string unread;
    SkinnedMeshData data;
    if (record == nullptr || !ReadAssetBytes(*record, bytes, unread) || !LoadSkinnedMeshFromBytes(bytes, data)
        || data.Skinning.SkeletonPath != skeletonPath)
        return std::nullopt;
    return FleshOf(data);
}
} // namespace

SkeletonMesh ReadMeshOn(const AssetRegistry& registry, std::span<const std::string> meshes,
                        const std::string& skeletonPath, const std::string& wanted)
{
    std::vector<std::string> candidates(meshes.begin(), meshes.end());
    std::ranges::stable_sort(candidates, std::ranges::greater{},
                             [&](const std::string& mesh) { return CommonStart(mesh, skeletonPath); });
    if (!wanted.empty())
        candidates.insert(candidates.begin(), wanted);
    for (std::string& mesh : candidates)
        if (std::optional<BoundFlesh> flesh = FleshOnSkeleton(registry, mesh, skeletonPath))
            return { .Path = std::move(mesh), .Flesh = *std::move(flesh) };
    return {};
}
