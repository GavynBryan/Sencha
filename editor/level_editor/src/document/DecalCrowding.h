#pragma once

#include "document/DecalPlacement.h"

#include <ecs/EntityId.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// The most decals that may lie under another at any one place. With it that is four layers, as many as
// docs/renderer/constraints.md, "Decals", measures.
inline constexpr std::size_t kMostDecalsUnderOne = 3;

struct CrowdedDecal
{
    EntityId Entity;
    std::size_t Under = 0; // at the worst place, more than kMostDecalsUnderOne
};

// Judged by the decals' boxes at 64 places over each picture, so a pile smaller than an eighth of it may go unseen.
// `decals` is in document order.
[[nodiscard]] std::vector<CrowdedDecal> CrowdedDecalsOf(std::span<const DecalPlacement> decals);

// The order that lays `decal` over each of `others` it overlaps, by the same test. 0 where it overlaps none.
[[nodiscard]] std::int32_t OrderAbove(const DecalPlacement& decal, std::span<const DecalPlacement> others);
