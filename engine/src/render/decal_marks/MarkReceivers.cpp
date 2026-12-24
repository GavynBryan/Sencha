#include <render/decal_marks/MarkReceivers.h>

#include <assets/static_mesh/MeshTriangles.h>
#include <ecs/World.h>
#include <math/geometry/3d/AabbTransform.h>
#include <physics/MovedByPhysics.h>
#include <render/MaterialCache.h>
#include <render/MaterialSetCache.h>
#include <render/MeshOverrides.h>
#include <render/TakesDecals.h>
#include <render/extract/SkinnedMeshPose.h>
#include <render/extract/StraddlingMeshes.h>
#include <render/skinned_mesh/SkinnedMeshCache.h>
#include <render/skinned_mesh/SkinnedMeshComponent.h>
#include <render/static_mesh/StaticMeshCache.h>
#include <world/transform/PresentationPose.h>
#include <world/transform/PropagationOrderCache.h>

#include <algorithm>
#include <iterator>

namespace
{
std::optional<MarkReceiver> ReceiverOf(const MarkSurroundings& around, EntityId entity,
                                       const StaticMeshComponent& drawn, const Transform3f& toWorld)
{
    const GpuStaticMesh* mesh = around.Meshes.Get(drawn.Mesh);
    const std::vector<MaterialHandle>* authored = around.MaterialSets.Get(drawn.Materials);
    if (!drawn.Visible || mesh == nullptr || authored == nullptr || around.Meshes.Triangles(drawn.Mesh) == nullptr)
        return std::nullopt;
    const EffectiveMeshDraw effective =
        ApplyMeshOverrides(around.Entities.TryGetIfRegistered<MeshOverrides>(entity), drawn.Materials,
                           drawn.SectionMask, *mesh, authored->size());
    const std::vector<MaterialHandle>* materials = around.MaterialSets.Get(effective.Materials);
    if (materials == nullptr)
        return std::nullopt;
    const std::uint32_t sections = effective.SectionMask & SectionsThatTakeDecals(*mesh, *materials, around.Materials);
    if (sections == 0)
        return std::nullopt;
    return MarkReceiver{ .Entity = entity, .Mesh = drawn.Mesh, .ToWorld = toWorld, .Sections = sections };
}

bool IsAtOrBelow(const World& world, EntityId entity, EntityId ancestor)
{
    while (entity.IsValid() && entity != ancestor)
    {
        const Parent* parent = world.TryGetIfRegistered<Parent>(entity);
        entity = parent != nullptr ? parent->Entity : EntityId{};
    }
    return entity == ancestor;
}

std::vector<EntityId> TargetAndWhatIsAttachedToIt(const World& world, EntityId target)
{
    std::vector<EntityId> group{ target };
    const PropagationOrderCache* order = world.TryGetResource<PropagationOrderCache>();
    if (order == nullptr)
        return group;
    std::vector<std::uint32_t> below;
    order->AppendDescendantsOfRoot(PresentationRootOf(world, target), below);
    for (const std::uint32_t index : below)
    {
        const EntityId child = order->GetOrder()[index].Child;
        if (child != target && world.IsAlive(child) && IsAtOrBelow(world, child, target))
            group.push_back(child);
    }
    return group;
}

bool IsInsideSkinnedMesh(const MarkSurroundings& around, EntityId entity, const SkinnedMeshComponent& skinned,
                         const Transform3f& toWorld, const Vec3d& point)
{
    if (around.SkinnedMeshes == nullptr || !skinned.Visible || around.SkinnedMeshes->Get(skinned.Mesh) == nullptr)
        return false;
    constexpr float kLastTick = 1.0f; // as `toWorld` is
    const SkinnedMeshPose pose =
        SkinnedMeshPoseOf(around.Entities, entity, skinned.Mesh, *around.SkinnedMeshes, around.Skeletons);
    const Aabb3d bounds = SkinnedMeshLocalBounds(pose, skinned.Mesh, *around.SkinnedMeshes, kLastTick);
    return TransformAabb(bounds, toWorld.ToMat4()).Contains(point);
}

void AppendReceiverAndItsHalfBeyondLink(const MarkSurroundings& around, const MarkReceiver& receiver,
                                        std::vector<MarkReceiver>& receivers)
{
    receivers.push_back(receiver);
    const auto half = std::ranges::find(around.Straddling, receiver.Entity, &StraddlingMesh::Entity);
    if (half == around.Straddling.end())
        return;
    receivers.push_back(receiver);
    receivers.back().ToWorld = half->CarriedPose;
    receivers.back().BeyondLink = true;
}
} // namespace

void StillMeshSearch::Find(const MarkSurroundings& around, std::span<const DecalBox> boxes,
                           std::vector<StillMesh>& found)
{
    found.clear();
    BoxBounds.clear();
    Aabb3d everyBox = Aabb3d::Empty();
    for (const DecalBox& box : boxes)
    {
        BoxBounds.push_back(BoundsInSurfaceSpace(box, Transform3f::Identity()));
        everyBox.ExpandToInclude(BoxBounds.back());
    }
    if (boxes.empty())
        return;

    StaticMeshes.In(around.Entities).ForEachChunk([&](auto& view) {
        const auto meshes = view.template Read<StaticMeshComponent>();
        const auto transforms = view.template Read<WorldTransform>();
        for (std::uint32_t i = 0; i < view.Count(); ++i)
        {
            const GpuStaticMesh* mesh = around.Meshes.Get(meshes[i].Mesh);
            if (mesh == nullptr)
                continue;
            const Transform3f& toWorld = transforms[i].Value;
            const Aabb3d bounds = TransformAabb(mesh->LocalBounds, toWorld.ToMat4());
            const auto reachesInto = [&](const Aabb3d& box) { return bounds.Intersects(box); };
            if (!reachesInto(everyBox) || std::ranges::none_of(BoxBounds, reachesInto)
                || IsMovedByPhysics(around.Entities, view.Entity(i)))
                continue;
            if (const auto receiver = ReceiverOf(around, view.Entity(i), meshes[i], toWorld))
                found.push_back({ .Receiver = *receiver, .WorldBounds = bounds });
        }
    });
}

MeshesOfTarget FindMeshesOfTarget(const MarkSurroundings& around, EntityId target, const Vec3d& point)
{
    MeshesOfTarget meshes;
    if (!target.IsValid())
        return meshes;
    if (!around.Entities.IsAlive(target))
    {
        meshes.OnlyThese = true; // struck, and gone since with its marks
        return meshes;
    }
    bool struckSkin = false;
    for (const EntityId entity : TargetAndWhatIsAttachedToIt(around.Entities, target))
    {
        const WorldTransform* transform = around.Entities.TryGetIfRegistered<WorldTransform>(entity);
        if (transform == nullptr)
            continue;
        if (const auto* skinned = around.Entities.TryGetIfRegistered<SkinnedMeshComponent>(entity))
        {
            meshes.OnlyThese = true;
            struckSkin = struckSkin || IsInsideSkinnedMesh(around, entity, *skinned, transform->Value, point);
        }
        if (const auto* drawn = around.Entities.TryGetIfRegistered<StaticMeshComponent>(entity))
        {
            meshes.OnlyThese = true;
            if (const auto receiver = ReceiverOf(around, entity, *drawn, transform->Value))
                AppendReceiverAndItsHalfBeyondLink(around, *receiver, meshes.Receivers);
        }
    }
    if (struckSkin)
        meshes.Receivers.clear();
    return meshes;
}

std::optional<BoxOnTarget> MoveBoxOntoTarget(const MarkSurroundings& around, const DecalBox& box,
                                             std::span<const MarkReceiver> receivers)
{
    FacingPointQuery query{ .From = box.Center,
                            .WantedNormal = box.Rotation.RotateVector(Vec3d(0.0f, 0.0f, 1.0f)),
                            .Reach = kFarthestMarkFromTarget,
                            .LargestFacingAngle = box.LargestFacingAngle };
    const MarkReceiver* nearest = nullptr;
    BoxOnTarget moved{ .Box = box, .Receivers = {} };
    for (const MarkReceiver& receiver : receivers)
    {
        const std::optional<FacingPoint> point =
            around.Meshes.Triangles(receiver.Mesh)->NearestFacing(query, receiver.ToWorld, receiver.Sections);
        if (!point.has_value())
            continue;
        nearest = &receiver;
        query.Reach = (point->Position - box.Center).Magnitude(); // so the next one found is nearer
        moved.Box.Center = point->Position;
    }
    if (nearest == nullptr)
        return std::nullopt;
    std::ranges::copy_if(receivers, std::back_inserter(moved.Receivers), [&](const MarkReceiver& receiver) {
        return receiver.BeyondLink == nearest->BeyondLink;
    });
    return moved;
}
