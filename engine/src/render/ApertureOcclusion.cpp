#include <render/ApertureOcclusion.h>

#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <physics/LevelGeometry.h>
#include <physics/PhysicsQueries.h>
#include <render/RenderQueue.h>
#include <spatial/sight/SightTest.h>

#include <algorithm>
#include <cassert>
#include <cmath>

namespace
{
// Metres a see-through box is grown by, so a hit on its own face lands inside it.
constexpr float kSeeThroughMargin = 0.01f;

[[nodiscard]] bool DrawnLevelBlocks(const SightResult& sight, const ApertureOcclusionInputs& inputs,
                                    std::span<const Aabb3d> seeThrough)
{
    if (sight.Outcome != SightOutcome::Blocked)
        return false;
    const World& world = *inputs.Entities;
    if (!world.IsAlive(sight.HitEntity) || !IsLevelGeometry(world, sight.HitEntity)
        || !inputs.Visible->Contains(world.GetEntityPartition(sight.HitEntity)))
    {
        return false;
    }
    return std::ranges::none_of(seeThrough, [&](const Aabb3d& box) { return box.Contains(sight.HitPoint); });
}
} // namespace

void CollectSeeThroughBounds(const RenderQueue& queue, std::vector<Aabb3d>& out)
{
    out.clear();
    const Vec3d margin(kSeeThroughMargin, kSeeThroughMargin, kSeeThroughMargin);
    const auto add = [&](const RenderQueueItem& item) {
        out.push_back(Aabb3d::FromMinMax(item.WorldBounds.Min - margin, item.WorldBounds.Max + margin));
    };
    for (const RenderQueueItem& item : queue.Transparent())
        add(item);
    for (const RenderQueueItem& item : queue.Opaque())
        if ((static_cast<std::uint8_t>(item.Pipeline) & kOpaquePipelineMaskedBit) != 0)
            add(item);
}

std::uint32_t ApertureSightLinesPerSide(const NdcBounds& screen, RenderExtent extent)
{
    const float width = (screen.Max[0] - screen.Min[0]) * 0.5f * static_cast<float>(extent.Width);
    const float height = (screen.Max[1] - screen.Min[1]) * 0.5f * static_cast<float>(extent.Height);
    const float lines = std::ceil(std::max(width, height) / kApertureSightSpacingPixels);
    if (!(lines < static_cast<float>(UINT32_MAX)))
        return UINT32_MAX;
    return std::max(1u, static_cast<std::uint32_t>(lines));
}

bool ApertureHidden(const ApertureFrame& frame, const NdcBounds& screen, const Vec3d& eye,
                    const ApertureOcclusionInputs& inputs, std::span<const Aabb3d> seeThrough)
{
    assert(inputs.Physics != nullptr && inputs.Entities != nullptr && inputs.Visible != nullptr);
    if (screen.WholeView || screen.IsEmpty())
        return false;
    const std::uint32_t lines = ApertureSightLinesPerSide(screen, inputs.Extent);
    if (lines > kApertureSightLinesPerSide)
        return false;

    const SightObserver observer{ .Eye = eye };
    const PhysicsQueryFilter filter{ .IncludeTriggers = false, .IncludeCharacters = false };
    const float step = 2.0f / static_cast<float>(lines);
    for (std::uint32_t across = 0; across < lines; ++across)
    {
        for (std::uint32_t up = 0; up < lines; ++up)
        {
            const float right = (static_cast<float>(across) + 0.5f) * step - 1.0f;
            const float rise = (static_cast<float>(up) + 0.5f) * step - 1.0f;
            const Vec3d point = frame.Origin + frame.Right * (right * frame.HalfExtents.X)
                              + frame.Up * (rise * frame.HalfExtents.Y);
            if (!DrawnLevelBlocks(TestSight(*inputs.Physics, observer, point, {}, filter), inputs, seeThrough))
                return false;
        }
    }
    return true;
}
