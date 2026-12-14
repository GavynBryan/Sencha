#pragma once

#include <zone/WorldPartitionIds.h>

#include <cstdint>

// Which image of an entity a draw shows, and which one an eye stands in: where the
// entity stands, or carried through a link.
// docs/renderer/straddling-meshes.md, "What a camera excludes".

inline constexpr std::uint64_t kImageWhereItStands = 0;
// The image of an eye past two different links, which no draw shows.
inline constexpr std::uint64_t kNoImage = UINT64_MAX;

// The image a link carries out of its `far` side.
[[nodiscard]] std::uint64_t CarriedRenderScope(LinkId link, DockSide far);

// The image an eye standing in `eye` is in once it looks in through the `near` side of `link`.
[[nodiscard]] std::uint64_t ImageSeenThrough(std::uint64_t eye, LinkId link, DockSide near);
