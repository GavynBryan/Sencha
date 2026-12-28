#include <render/ViewScratchNeeds.h>

#include <graphics/GpuFrameScratch.h>
#include <render/MeshInstanceData.h>
#include <render/MeshViewUniforms.h>

#include <algorithm>
#include <ranges>

namespace
{
constexpr std::uint64_t kStreamAlignment = GpuFrameScratch::kVertexAlignment;

[[nodiscard]] std::size_t PoolIndex(ScratchTag tag)
{
    return static_cast<std::size_t>(PoolOf(tag));
}

// A block starts on its own alignment, after streams that end on theirs.
[[nodiscard]] std::uint64_t ViewBlockBytes(std::uint64_t uniformAlignment)
{
    const std::uint64_t padding = uniformAlignment > kStreamAlignment ? uniformAlignment - kStreamAlignment : 0;
    return AlignedScratchBytes(sizeof(MeshViewUniforms), uniformAlignment) + padding;
}

[[nodiscard]] std::uint64_t InstanceBytes(std::size_t items)
{
    return AlignedScratchBytes(items * sizeof(MeshInstanceData), kStreamAlignment);
}

[[nodiscard]] ScratchNeed DecalScratchNeed(std::size_t decals)
{
    ScratchNeed need{};
    need[PoolIndex(ScratchTag::DecalInstanceData)] = InstanceBytes(decals);
    return need;
}

[[nodiscard]] ScratchNeed BlockAndInstancesNeed(ScratchTag block, ScratchTag instances, std::size_t items,
                                                std::uint64_t uniformAlignment)
{
    ScratchNeed need{};
    if (items == 0)
        return need;
    need[PoolIndex(block)] += ViewBlockBytes(uniformAlignment);
    need[PoolIndex(instances)] += InstanceBytes(items);
    return need;
}
} // namespace

ScratchNeed BlendedScratchNeed(std::size_t items, std::uint64_t uniformAlignment)
{
    return BlockAndInstancesNeed(ScratchTag::ForwardViewUniforms, ScratchTag::ForwardInstanceData, items,
                                 uniformAlignment);
}

ScratchNeed MirroredScratchNeed(std::size_t items, std::uint64_t uniformAlignment)
{
    return BlockAndInstancesNeed(ScratchTag::MirroredViewUniforms, ScratchTag::MirroredInstanceData, items,
                                 uniformAlignment);
}

LinkedViewScratchNeeds ScratchNeedsOf(const RenderQueue& queue, std::uint64_t uniformAlignment)
{
    LinkedViewScratchNeeds needs;
    // The opaque items and the decals over them draw with one block.
    needs.Essential[PoolIndex(ScratchTag::ForwardViewUniforms)] = ViewBlockBytes(uniformAlignment);
    needs.Essential[PoolIndex(ScratchTag::ForwardInstanceData)] = InstanceBytes(queue.Opaque().size());
    needs.Essential =
        CombinedNeed(needs.Essential, BlendedScratchNeed(queue.Transparent().size(), uniformAlignment));
    needs.Optional = DecalScratchNeed(queue.Decals().size());
    return needs;
}

LinkedViewScratchNeeds ScratchNeedsOf(const RenderViewFrame& view, std::size_t surfaces, std::uint64_t uniformAlignment)
{
    LinkedViewScratchNeeds needs = ScratchNeedsOf(view.Queue, uniformAlignment);
    needs.Essential[PoolIndex(ScratchTag::LinkedViewSurfaces)] +=
        AlignedScratchBytes(surfaces * sizeof(LinkedViewSurfaceInstance), kStreamAlignment);
    if (view.MirrorsSceneOnScreen)
        needs.Optional =
            CombinedNeed(needs.Optional, MirroredScratchNeed(view.Queue.Transparent().size(), uniformAlignment));
    if (view.PolishedMirrorsSceneOnScreen && view.Lights.NeedsReflectionPipelines)
        needs.Optional =
            CombinedNeed(needs.Optional, MirroredScratchNeed(view.Queue.MayBePolishedCount(), uniformAlignment));
    // The last billboard reads a record past it as its next. The pass's view block shares the Optional pool.
    const std::size_t particles = view.Particles.Instances.empty() ? 0 : view.Particles.Instances.size() + 1;
    needs.Optional[PoolIndex(ScratchTag::ParticleInstances)] +=
        (particles > 0 ? ViewBlockBytes(uniformAlignment) : 0)
        + AlignedScratchBytes(particles * sizeof(ParticleRenderInstance), kStreamAlignment)
        + AlignedScratchBytes(view.Particles.MeshInstances.size() * sizeof(ParticleMeshInstance), kStreamAlignment);
    return needs;
}

bool FitsBeside(const ScratchRoom& room, const ScratchNeed& keptFree, std::span<const RenderViewFrame> views,
                std::uint64_t uniformAlignment)
{
    ScratchNeed all = keptFree;
    for (const RenderViewFrame& view : views)
        all = CombinedNeed(all, ScratchNeedsOf(view, 0, uniformAlignment).Whole());
    return FitsScratch(room, all);
}

std::uint32_t DecalsThatFit(const ScratchRoom& room, const ScratchNeed& keptFree, std::uint32_t decals)
{
    const auto counts = std::views::iota(std::uint32_t{ 1 }, decals + 1);
    const auto firstPast = std::ranges::partition_point(counts, [&](std::uint32_t count) {
        return FitsScratch(room, CombinedNeed(keptFree, DecalScratchNeed(count)));
    });
    return static_cast<std::uint32_t>(firstPast - counts.begin());
}

bool MirroredFits(const ScratchRoom& room, const ScratchNeed& keptFree, std::size_t items,
                  std::uint64_t uniformAlignment)
{
    return FitsScratch(room, CombinedNeed(keptFree, MirroredScratchNeed(items, uniformAlignment)));
}
