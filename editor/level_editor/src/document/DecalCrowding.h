#pragma once

#include "DecalPlacement.h"

#include <ecs/EntityId.h>

#include <cstddef>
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
