#pragma once

#include "DecalPlacement.h"

#include <ecs/EntityId.h>

#include <cstddef>
#include <span>
#include <vector>

// How many decals one may lie over at any one place: with it, the four layers whose cost is measured in
// docs/renderer/constraints.md, "Decals".
inline constexpr std::size_t kMostDecalsUnderOne = 3;

struct CrowdedDecal
{
    EntityId Entity;
    std::size_t Under = 0; // at the worst place, more than kMostDecalsUnderOne
};

// Judged by the decals' boxes at 64 places over each picture, so a pile smaller than an eighth of it may go unseen.
// `decals` is in document order.
[[nodiscard]] std::vector<CrowdedDecal> CrowdedDecalsOf(std::span<const DecalPlacement> decals);
