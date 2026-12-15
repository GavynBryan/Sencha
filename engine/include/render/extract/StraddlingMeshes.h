#pragma once

#include <ecs/EntityId.h>
#include <ecs/Query.h>
#include <ecs/StoragePartitionId.h>
#include <ecs/StoragePartitionSet.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/Plane.h>
#include <math/geometry/3d/Transform3d.h>
#include <render/extract/EntityImage.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>
#include <zone/DisplacedEntities.h>
#include <zone/WorldPartitionIds.h>

#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

class RecentLinkExits;
class SkinnedMeshCache;
class StaticMeshCache;
class World;
struct ResolvedLink;

// One mesh reaching through an opening it stands in front of, drawn as two halves:
// docs/renderer/straddling-meshes.md.
struct StraddlingMesh
{
    EntityId Entity{};
    StoragePartitionId StoredIn{};
    LinkId Link{};
    DockSide Near = DockSide::A;
    StoragePartitionId NearPartition{};
    StoragePartitionId FarPartition{};
    // Where the mesh's ordinary draw would put it, and that taken through the link.
    Transform3f Pose{};
    Transform3f CarriedPose{};
    // The planes whose fronts the near and far halves keep.
    Plane NearPlane{};
    Plane FarPlane{};
    EntityImage Carried = EntityImage::None();
};

// The RenderEntityKey scope a far half casts its shadow under. An entity straddles at
// most one link a frame, so the scope only tells its two halves apart.
inline constexpr std::uint64_t kCarriedHalfCasterScope = 1;

// Whether a root in front of the end `near` of `link` may be drawn through it:
// the end shows the way through, or the root came out of it.
[[nodiscard]] bool AdmitsStraddleThrough(const ResolvedLink& link, DockSide near, EntityId root,
                                         const RecentLinkExits* exits);

// The frame's straddling meshes, built once before any view extracts and read by
// every view's mesh and shadow-caster extraction.
class StraddlingMeshTable
{
public:
    // `active` is ActiveLinksOf(world) and `visible` the frame's visibility
    // partitions. With no active link it clears the table and returns.
    void Build(const World& world, std::span<const ResolvedLink> active, const StoragePartitionSet& visible,
               const StaticMeshCache& meshes, const SkinnedMeshCache* skinnedMeshes, double interpolationAlpha);

    [[nodiscard]] std::span<const StraddlingMesh> Entries() const { return Entries_; }
    [[nodiscard]] bool Empty() const { return Entries_.empty(); }
    // Whether the last Build had an active link, so a half may be drawn through one.
    [[nodiscard]] bool LinksActive() const { return LinksActive_; }

    // Keeps every entry out of a view's ordinary walks; seals `view`.
    void WithholdFrom(DisplacedInView& view) const;

private:
    struct NearEnd
    {
        const ResolvedLink* Link = nullptr;
        DockSide Side = DockSide::A;
        // Held by value: every root is tested against every end's frame.
        ApertureFrame Frame{};
    };
    struct NearRoot
    {
        EntityId Root{};
        // Its stretch of RootEnds: the ends it stands in front of and may be drawn through.
        std::uint32_t FirstEnd = 0;
        std::uint32_t EndCount = 0;
    };

    // The one place that answers which roots stand near an opening; a spatial
    // index replaces its walk (docs/deferred.md).
    void CollectRootsNearOpenings(const World& world, const StoragePartitionSet& visible,
                                  std::span<const ResolvedLink> active, double interpolationAlpha);
    void ConsiderRoot(EntityId root, const WorldTransformHistory& history, const RecentLinkExits* exits,
                      double interpolationAlpha);
    void CollectGroups(const World& world);
    void ClassifyMeshes(const World& world, const StaticMeshCache& meshes, const SkinnedMeshCache* skinnedMeshes,
                        double interpolationAlpha);

    std::vector<StraddlingMesh> Entries_;
    bool LinksActive_ = false;
    const World* LastWorld = nullptr;
    std::optional<Query<Read<WorldTransformHistory>, Without<Parent>>> Roots;
    StoragePartitionSet Walked;
    std::vector<NearEnd> Ends;
    std::vector<NearRoot> NearRoots;
    std::vector<std::uint32_t> RootEnds;
    // Each group member with the index of its root in NearRoots.
    std::vector<std::pair<EntityId, std::uint32_t>> Members;
    std::vector<std::uint32_t> Below;
    DisplacedInView Displaced;
};
