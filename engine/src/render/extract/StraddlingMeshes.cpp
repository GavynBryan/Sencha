#include <render/extract/StraddlingMeshes.h>

#include <ecs/World.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <render/StaticMeshComponent.h>
#include <render/extract/ExtractedPose.h>
#include <render/skinned_mesh/SkinnedMeshCache.h>
#include <render/skinned_mesh/SkinnedMeshComponent.h>
#include <render/static_mesh/StaticMeshCache.h>
#include <world/RuntimeWorld.h>
#include <world/transform/PropagationOrderCache.h>
#include <zone/DisplacedEntities.h>
#include <zone/RecentLinkExits.h>
#include <zone/ResolvedLinks.h>

#include <algorithm>

namespace
{
    constexpr std::uint32_t kNoRoot = UINT32_MAX;

    StoragePartitionId PartitionOfEnd(const ResolvedLink& link, DockSide side)
    {
        return ExitPartition(link, OtherSide(side));
    }

    bool AnyExitThrough(const RecentLinkExits* exits, LinkId link, DockSide side)
    {
        return exits != nullptr && std::ranges::any_of(exits->Entries(), [&](const RecentLinkExit& exit) {
                   return exit.Link == link && exit.Exit == side;
               });
    }

    // A skinned mesh answers with its rest bounds: docs/renderer/straddling-meshes.md, "Bounds".
    const Aabb3d* LocalBoundsOf(const World& world, EntityId entity, const StaticMeshCache& meshes,
                                const SkinnedMeshCache* skinnedMeshes)
    {
        if (const StaticMeshComponent* mesh = world.TryGetIfRegistered<StaticMeshComponent>(entity))
        {
            const GpuStaticMesh* gpu = mesh->Visible ? meshes.Get(mesh->Mesh) : nullptr;
            return gpu != nullptr ? &gpu->LocalBounds : nullptr;
        }
        if (skinnedMeshes == nullptr)
            return nullptr;
        if (const SkinnedMeshComponent* mesh = world.TryGetIfRegistered<SkinnedMeshComponent>(entity))
        {
            const GpuStaticMesh* gpu = mesh->Visible ? skinnedMeshes->Get(mesh->Mesh) : nullptr;
            return gpu != nullptr ? &gpu->LocalBounds : nullptr;
        }
        return nullptr;
    }
} // namespace

bool AdmitsStraddleThrough(const ResolvedLink& link, DockSide near, EntityId root, const RecentLinkExits* exits)
{
    return ShowsWayThrough(link, near) || (exits != nullptr && exits->CameOutOf(root, link.Id, near));
}

std::uint64_t CarriedRenderScope(LinkId link, DockSide far)
{
    return (link.Value << 1) | (far == DockSide::B ? 1u : 0u);
}

void StraddlingMeshTable::Build(const World& world, std::span<const ResolvedLink> active,
                                const StoragePartitionSet& visible, const StaticMeshCache& meshes,
                                const SkinnedMeshCache* skinnedMeshes, double interpolationAlpha)
{
    Entries_.clear();
    if (active.empty() || !world.IsRegistered<WorldTransformHistory>() || !world.IsRegistered<Parent>())
        return;

    CollectRootsNearOpenings(world, visible, active, interpolationAlpha);
    if (NearRoots.empty())
        return;
    CollectGroups(world);
    ClassifyMeshes(world, meshes, skinnedMeshes, interpolationAlpha);
}

void StraddlingMeshTable::WithholdFrom(DisplacedInView& view) const
{
    for (const StraddlingMesh& entry : Entries_)
        view.Withhold(entry.Entity, entry.StoredIn);
    view.Seal();
}

void StraddlingMeshTable::CollectRootsNearOpenings(const World& world, const StoragePartitionSet& visible,
                                                   std::span<const ResolvedLink> active, double interpolationAlpha)
{
    NearRoots.clear();
    RootEnds.clear();
    Ends.clear();
    Walked.Clear();

    const RecentLinkExits* exits = world.TryGetResource<RecentLinkExits>();
    for (const ResolvedLink& link : active)
        for (const DockSide side : { DockSide::A, DockSide::B })
        {
            if (!ShowsWayThrough(link, side) && !AnyExitThrough(exits, link.Id, side))
                continue;
            Ends.push_back(NearEnd{ .Link = &link, .Side = side, .Frame = EndOf(link, side).Frame });
            if (visible.Contains(PartitionOfEnd(link, side)))
                Walked.Add(PartitionOfEnd(link, side));
        }
    if (Ends.empty())
        return;
    if (visible.Contains(PersistentStoragePartition))
        Walked.Add(PersistentStoragePartition);

    if (LastWorld != &world || !Roots.has_value())
    {
        Roots.emplace(world);
        LastWorld = &world;
    }
    Roots->ForEachChunkIn(Walked, [&](auto& view) {
        const auto histories = view.template Read<WorldTransformHistory>();
        for (std::uint32_t i = 0; i < view.Count(); ++i)
        {
            const EntityId root = view.Entity(i);
            const Vec3d at = ResolvePresentationPosition(histories[i], interpolationAlpha);
            const auto firstEnd = static_cast<std::uint32_t>(RootEnds.size());
            for (std::uint32_t end = 0; end < Ends.size(); ++end)
            {
                const NearEnd& near = Ends[end];
                if (!PointInFrontWithinApertureReach(*near.Frame, at, kApertureMoverReach))
                    continue;
                if (AdmitsStraddleThrough(*near.Link, near.Side, root, exits))
                    RootEnds.push_back(end);
            }
            const auto endCount = static_cast<std::uint32_t>(RootEnds.size()) - firstEnd;
            if (endCount > 0)
                NearRoots.push_back(NearRoot{ .Root = root, .FirstEnd = firstEnd, .EndCount = endCount });
        }
    });
}

void StraddlingMeshTable::CollectGroups(const World& world)
{
    Members.clear();
    std::ranges::sort(NearRoots, {}, &NearRoot::Root);
    for (std::uint32_t root = 0; root < NearRoots.size(); ++root)
        Members.emplace_back(NearRoots[root].Root, root);

    const PropagationOrderCache* order = world.TryGetResource<PropagationOrderCache>();
    if (order == nullptr)
        return;
    const std::vector<PropagationEntry>& entries = order->GetOrder();
    RootOfOrderEntry.assign(entries.size(), kNoRoot);
    for (std::uint32_t index = 0; index < entries.size(); ++index)
    {
        const PropagationEntry& entry = entries[index];
        std::uint32_t root = kNoRoot;
        if (entry.ParentOrderIndex < index)
            root = RootOfOrderEntry[entry.ParentOrderIndex];
        else if (const auto found = std::ranges::lower_bound(NearRoots, entry.Parent, {}, &NearRoot::Root);
                 found != NearRoots.end() && found->Root == entry.Parent)
            root = static_cast<std::uint32_t>(found - NearRoots.begin());
        RootOfOrderEntry[index] = root;
        if (root != kNoRoot && world.IsAlive(entry.Child))
            Members.emplace_back(entry.Child, root);
    }
}

void StraddlingMeshTable::ClassifyMeshes(const World& world, const StaticMeshCache& meshes,
                                         const SkinnedMeshCache* skinnedMeshes, double interpolationAlpha)
{
    for (const auto& [entity, rootIndex] : Members)
    {
        const Aabb3d* local = LocalBoundsOf(world, entity, meshes, skinnedMeshes);
        const WorldTransform* transform = world.TryGetIfRegistered<WorldTransform>(entity);
        if (local == nullptr || transform == nullptr)
            continue;
        const Transform3f pose = ExtractedPoseOf(world, entity, *transform, interpolationAlpha);
        const NearRoot& root = NearRoots[rootIndex];
        for (const std::uint32_t endIndex : std::span(RootEnds).subspan(root.FirstEnd, root.EndCount))
        {
            const ResolvedLink& link = *Ends[endIndex].Link;
            const DockSide near = Ends[endIndex].Side;
            const ApertureFrame& nearFrame = *EndOf(link, near).Frame;
            if (!PlacedBoxReachesThroughAperture(nearFrame, *local, pose))
                continue;
            const ApertureFrame& farFrame = *EndOf(link, OtherSide(near)).Frame;
            Entries_.push_back(StraddlingMesh{
                .Entity = entity,
                .StoredIn = world.GetEntityPartition(entity),
                .Link = link.Id,
                .Near = near,
                .NearPartition = PartitionOfEnd(link, near),
                .FarPartition = ExitPartition(link, near),
                .Pose = pose,
                .CarriedPose = MappingFrom(link, near) * pose,
                .NearPlane = Plane::FromNormalAndPoint(nearFrame.Normal, nearFrame.Origin),
                .FarPlane = Plane::FromNormalAndPoint(farFrame.Normal, farFrame.Origin),
                .CarriedScope = CarriedRenderScope(link.Id, OtherSide(near)),
            });
            break;
        }
    }
}
