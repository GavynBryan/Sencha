#pragma once

#include "authoring/AnatomyFit.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

using FleshPoints = std::vector<std::uint32_t>; // of BoundFlesh

// Which points each bone's part has, the bones that are no part having none, and whose part each bone is in.
struct PartFlesh
{
    std::vector<FleshPoints> Of;
    std::vector<std::size_t> Into;
};

// The bones that are parts of their own, every other one's flesh gone into the part it belongs with.
[[nodiscard]] PartFlesh FoldIntoParts(const BoundFlesh& flesh, const SkeletonData& skeleton,
                                      std::span<const Transform3f> bound, const AnatomyFitSettings& settings);

// How near two parts' flesh comes, squared.
[[nodiscard]] float FleshGap(const BoundFlesh& flesh, const FleshPoints& a, const FleshPoints& b);
