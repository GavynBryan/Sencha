#include "DecalCrowding.h"

#include <math/spatial/BoundsTree.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

namespace
{
    constexpr int kPlacesAcross = 8;

    // Whether the box covers a place of another decal's picture, which reaches `depth` to either side of it.
    bool Covers(const DecalBox& box, const Vec3d& place, float depth)
    {
        const Vec3d local = box.Rotation.Inverse().RotateVector(place - box.Center);
        return std::abs(local.X) <= box.Size.X * 0.5f && std::abs(local.Y) <= box.Size.Y * 0.5f
            && std::abs(local.Z) <= box.Size.Z * 0.5f + depth;
    }

    // Decals hung from two different meshes lie on one each, so never on each other.
    bool MayShareASurface(const DecalPlacement& a, const DecalPlacement& b)
    {
        return !a.OnlyOnMesh.IsValid() || !b.OnlyOnMesh.IsValid() || a.OnlyOnMesh == b.OnlyOnMesh;
    }

    Vec3d FacingOf(const DecalBox& box)
    {
        return box.Rotation.RotateVector(Vec3d(0, 0, 1));
    }

    std::size_t MostAtOnePlace(const DecalBox& over, std::span<const DecalBox* const> under)
    {
        std::size_t most = 0;
        for (int row = 0; row < kPlacesAcross; ++row)
            for (int column = 0; column < kPlacesAcross; ++column)
            {
                const Vec3d local{ ((static_cast<float>(column) + 0.5f) / kPlacesAcross - 0.5f) * over.Size.X,
                                   ((static_cast<float>(row) + 0.5f) / kPlacesAcross - 0.5f) * over.Size.Y, 0.0f };
                const Vec3d place = over.Center + over.Rotation.RotateVector(local);
                const auto covering = std::ranges::count_if(
                    under, [&](const DecalBox* box) { return Covers(*box, place, over.Size.Z * 0.5f); });
                most = std::max(most, static_cast<std::size_t>(covering));
            }
        return most;
    }
}

std::vector<CrowdedDecal> CrowdedDecalsOf(std::span<const DecalPlacement> decals)
{
    std::vector<BoundsTreeItem> items;
    for (const DecalPlacement& decal : decals)
        items.push_back({ .Bounds = BoundsInSurfaceSpace(decal.Box, Transform3f::Identity()),
                          .Centre = decal.Box.Center });
    BoundsTree byPlace;
    byPlace.Build(items);

    std::vector<CrowdedDecal> crowded;
    for (std::uint32_t i = 0; i < decals.size(); ++i)
    {
        const DecalPlacement& over = decals[i];
        std::vector<const DecalBox*> under;
        byPlace.VisitMeeting(items[i].Bounds, [&](std::uint32_t j) {
            const DecalPlacement& other = decals[j];
            if (std::pair(other.Order, j) < std::pair(over.Order, i) && MayShareASurface(over, other)
                && FacingOf(other.Box).Dot(FacingOf(over.Box)) > 0.0f)
                under.push_back(&other.Box);
        });
        const std::size_t most = under.size() > kMostDecalsUnderOne ? MostAtOnePlace(over.Box, under) : 0;
        if (most > kMostDecalsUnderOne)
            crowded.push_back({ .Entity = over.Entity, .Under = most });
    }
    return crowded;
}
