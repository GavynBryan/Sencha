#include <render/extract/StraddlingMeshes.h>

#include <ecs/World.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <render/StaticMeshComponent.h>
#include <render/extract/ExtractedPose.h>
#include <render/extract/RenderExtractionSystem.h>
#include <render/extract/SkinnedMeshPose.h>
#include <render/skinned_mesh/SkinnedMeshCache.h>
#include <render/skinned_mesh/SkinnedMeshComponent.h>
#include <render/static_mesh/StaticMeshCache.h>
#include <world/RuntimeWorld.h>
#include <world/transform/PresentationPose.h>
#include <world/transform/PropagationOrderCache.h>
#include <zone/CrossingPoints.h>
#include <zone/DisplacedEntities.h>
#include <zone/RecentLinkExits.h>
#include <zone/ResolvedLinks.h>

#include <algorithm>
#include <optional>

namespace
{
    StoragePartitionId PartitionOfEnd(const ResolvedLink& link, DockSide side)
    {
        return ExitPartition(link, OtherSide(side));
    }

    // Nothing for an entity that draws no resident mesh.
    std::optional<Aabb3d> LocalBoundsOf(const World& world, EntityId entity, const RenderExtractCaches& caches,
                                        double interpolationAlpha)
    {
        if (const StaticMeshComponent* mesh = world.TryGetIfRegistered<StaticMeshComponent>(entity))
        {
            const GpuStaticMesh* gpu = mesh->Visible ? caches.Meshes.Get(mesh->Mesh) : nullptr;
            return gpu != nullptr ? std::optional(gpu->LocalBounds) : std::nullopt;
        }
        const SkinnedMeshComponent* skinned = world.TryGetIfRegistered<SkinnedMeshComponent>(entity);
        if (skinned == nullptr || !skinned->Visible || caches.SkinnedMeshes == nullptr
            || caches.SkinnedMeshes->Get(skinned->Mesh) == nullptr)
            return std::nullopt;
        const SkinnedMeshPose pose =
            SkinnedMeshPoseOf(world, entity, skinned->Mesh, *caches.SkinnedMeshes, caches.Skeletons);
        return SkinnedMeshLocalBounds(pose, skinned->Mesh, *caches.SkinnedMeshes,
                                      static_cast<float>(interpolationAlpha));
    }

    // Where the root is drawn by the point it crosses an aperture by.
    Vec3d PresentedCrossingPoint(const CrossingPoints* points, EntityId root, const WorldTransformHistory& history,
                                 double interpolationAlpha)
    {
        const Vec3d* local = points != nullptr ? points->Find(root) : nullptr;
        if (local == nullptr)
            return ResolvePresentationPosition(history, interpolationAlpha);
        const Transform3f pose = ResolvePresentationPose(history, interpolationAlpha);
        return pose.Position + pose.Rotation.RotateVector(*local);
    }
} // namespace

void StraddlingMeshTable::Build(const World& world, std::span<const ResolvedLink> active,
                                const StoragePartitionSet& visible, const RenderExtractCaches& caches,
                                double interpolationAlpha)
{
    Entries_.clear();
    LinksActive_ = !active.empty();
    if (active.empty() || !world.IsRegistered<WorldTransformHistory>() || !world.IsRegistered<Parent>())
        return;

    CollectRootsNearOpenings(world, visible, active, interpolationAlpha);
    if (NearRoots.empty())
        return;
    CollectGroups(world);
    ClassifyMeshes(world, caches, interpolationAlpha);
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
    const CrossingPoints* points = world.TryGetResource<CrossingPoints>();
    for (const ResolvedLink& link : active)
        for (const DockSide side : { DockSide::A, DockSide::B })
        {
            if (!ShowsWayThrough(link, side) && !(exits != nullptr && exits->AnyCameOutOf(link.Id, side)))
                continue;
            Ends.push_back(NearEnd{ .Link = &link, .Side = side, .Frame = *EndOf(link, side).Frame });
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
    CollectDisplacedInto(world, Walked, Displaced);
    Roots->ForEachChunkIn(Walked, [&](auto& view) {
        const auto histories = view.template Read<WorldTransformHistory>();
        Displaced.ForEachRowDrawn(view, [&](std::uint32_t i) {
            const EntityId root = view.Entity(i);
            ConsiderRoot(root, PresentedCrossingPoint(points, root, histories[i], interpolationAlpha), exits);
        });
    });

    // A root stored in a zone nobody walks stands in one of those that are walked.
    for (const EntityId entity : Displaced.Standing)
        if (const WorldTransformHistory* history = world.TryGetIfRegistered<WorldTransformHistory>(entity);
            history != nullptr && world.TryGetIfRegistered<Parent>(entity) == nullptr)
            ConsiderRoot(entity, PresentedCrossingPoint(points, entity, *history, interpolationAlpha), exits);
}

void StraddlingMeshTable::ConsiderRoot(EntityId root, const Vec3d& at, const RecentLinkExits* exits)
{
    const auto firstEnd = static_cast<std::uint32_t>(RootEnds.size());
    const NearEnd* const ends = Ends.data();
    const auto endCount = static_cast<std::uint32_t>(Ends.size());
    for (std::uint32_t end = 0; end < endCount; ++end)
    {
        const NearEnd& near = ends[end];
        if (!PointInFrontWithinApertureReach(near.Frame, at, kStraddlingRootReach))
            continue;
        if (ShowsWayThroughTo(*near.Link, near.Side, root, exits))
            RootEnds.push_back(end);
    }
    const auto admitted = static_cast<std::uint32_t>(RootEnds.size()) - firstEnd;
    if (admitted > 0)
        NearRoots.push_back(NearRoot{ .Root = root, .FirstEnd = firstEnd, .EndCount = admitted });
}

void StraddlingMeshTable::CollectGroups(const World& world)
{
    Members.clear();
    for (std::uint32_t root = 0; root < NearRoots.size(); ++root)
        Members.emplace_back(NearRoots[root].Root, root);

    const PropagationOrderCache* order = world.TryGetResource<PropagationOrderCache>();
    if (order == nullptr)
        return;
    const std::vector<PropagationEntry>& entries = order->GetOrder();
    for (std::uint32_t root = 0; root < NearRoots.size(); ++root)
    {
        Below.clear();
        order->AppendDescendantsOfRoot(NearRoots[root].Root, Below);
        for (const std::uint32_t index : Below)
            if (world.IsAlive(entries[index].Child))
                Members.emplace_back(entries[index].Child, root);
    }
}

void StraddlingMeshTable::ClassifyMeshes(const World& world, const RenderExtractCaches& caches,
                                         double interpolationAlpha)
{
    for (const auto& [entity, rootIndex] : Members)
    {
        const std::optional<Aabb3d> local = LocalBoundsOf(world, entity, caches, interpolationAlpha);
        const WorldTransform* transform = world.TryGetIfRegistered<WorldTransform>(entity);
        if (!local || transform == nullptr)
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
                .Carried = EntityImage::CarriedOutOf(link.Id, OtherSide(near)),
            });
            break;
        }
    }
}
