#pragma once

#include <graphics/RenderExtent.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <render/ScreenBounds.h>

#include <cstdint>
#include <span>
#include <vector>

class PhysicsQueries;
class RenderQueue;
class StoragePartitionSet;
class World;

// Whether the main view can see an aperture at all, proven from the level's
// collision. docs/renderer/linked-views.md, "Hidden apertures".

// Pixels between neighbouring sight lines at most: a visible part of an aperture
// narrower than this can fall between two of them.
inline constexpr float kApertureSightSpacingPixels = 4.0f;
// Sight lines along each side of an aperture at most. One that needs more at
// kApertureSightSpacingPixels is too large on screen to prove hidden.
inline constexpr std::uint32_t kApertureSightLinesPerSide = 8;

// What a proof reads: the level's collision, the partitions the frame draws, and
// the main view's queue, whose see-through surfaces let sight past collision.
struct ApertureOcclusionInputs
{
    const PhysicsQueries* Physics = nullptr;
    const World* Entities = nullptr;
    const StoragePartitionSet* Visible = nullptr;
    const RenderQueue* Seen = nullptr;
    RenderExtent Extent{};
};

// The bounds of every blended or alpha-masked item in `queue`.
void CollectSeeThroughBounds(const RenderQueue& queue, std::vector<Aabb3d>& out);

// How many sight lines along each side an aperture covering `screen` needs.
[[nodiscard]] std::uint32_t ApertureSightLinesPerSide(const NdcBounds& screen, RenderExtent extent);

// True only when every sight line from `eye` to a grid over the rectangle meets
// drawn level geometry first: static collision in a visible partition, outside
// every `seeThrough` box. Anything else, a moving body included, lets sight through.
[[nodiscard]] bool ApertureHidden(const ApertureFrame& frame, const NdcBounds& screen, const Vec3d& eye,
                                  const ApertureOcclusionInputs& inputs, std::span<const Aabb3d> seeThrough);
