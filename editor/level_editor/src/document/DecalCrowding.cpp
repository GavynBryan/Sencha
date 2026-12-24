#include "DecalCrowding.h"

#include <math/spatial/BoundsTree.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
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

    Vec3d FacingOf(const DecalBox& box)
    {
        return box.Rotation.RotateVector(Vec3d(0, 0, 1));
    }

    // Not those hung from two different meshes, which lie on one each, nor those on the two sides of a thin wall.
    bool MayLieOnEachOther(const DecalPlacement& a, const DecalPlacement& b)
    {
        const bool mayShareASurface =
            !a.OnlyOnMesh.IsValid() || !b.OnlyOnMesh.IsValid() || a.OnlyOnMesh == b.OnlyOnMesh;
        return mayShareASurface && FacingOf(a.Box).Dot(FacingOf(b.Box)) > 0.0f;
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

    // Asked both ways, as a small decal can lie between the places tried over a large one.
    bool Overlap(const DecalPlacement& a, const DecalPlacement& b)
    {
        const DecalBox* const boxA = &a.Box;
        const DecalBox* const boxB = &b.Box;
        return MayLieOnEachOther(a, b)
            && (MostAtOnePlace(a.Box, { &boxB, 1 }) != 0 || MostAtOnePlace(b.Box, { &boxA, 1 }) != 0);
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
            if (std::pair(other.Order, j) < std::pair(over.Order, i) && MayLieOnEachOther(over, other))
                under.push_back(&other.Box);
        });
        const std::size_t most = under.size() > kMostDecalsUnderOne ? MostAtOnePlace(over.Box, under) : 0;
        if (most > kMostDecalsUnderOne)
            crowded.push_back({ .Entity = over.Entity, .Under = most });
    }
    return crowded;
}

std::int32_t OrderAbove(const DecalPlacement& decal, std::span<const DecalPlacement> others)
{
    constexpr std::int32_t kHighest = std::numeric_limits<std::int32_t>::max();
    std::optional<std::int32_t> highest;
    for (const DecalPlacement& other : others)
        if (Overlap(decal, other))
            highest = std::max(highest.value_or(other.Order), other.Order);
    return highest.has_value() ? std::min(*highest, kHighest - 1) + 1 : 0;
}
