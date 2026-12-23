#include "UnmovingColliders.h"

#include "EditorDocument.h"
#include "PlacedComponents.h"

#include <gameplay_tags/GameplayTagRegistry.h>
#include <math/geometry/3d/Aabb3d.h>
#include <physics/CollisionShapeTriangles.h>
#include <physics/components/CharacterController.h>
#include <physics/components/Collider.h>
#include <physics/components/RigidBody.h>
#include <spatial/acoustic/SoundBlocker.h>
#include <world/registry/Registry.h>

#include <algorithm>
#include <cstddef>
#include <span>
#include <utility>

namespace
{
// Metres along its longest side. Sound goes round less than this almost as if it were not there, and each one costs
// the bake as many cells as a wall does.
constexpr float kSmallestWall = 0.75f;

bool Moves(const World& world, EntityId entity)
{
    const RigidBody* body = world.TryGetIfRegistered<RigidBody>(entity);
    return (body != nullptr && body->Motion != BodyMotion::Static)
        || world.TryGetIfRegistered<CharacterController>(entity) != nullptr;
}

bool MovesOrHangsOnWhatMoves(const EditorScene& scene, const World& world, EntityId entity)
{
    // As many as there are entities is a cycle, in damaged parentage.
    for (std::size_t remaining = world.EntityCount(); entity.IsValid() && remaining > 0; --remaining)
    {
        if (Moves(world, entity))
            return true;
        entity = scene.GetParent(entity);
    }
    return false;
}

std::vector<Vec3d> CornersOf(const CollisionShape& shape, const Transform3f& place)
{
    std::vector<Vec3d> corners;
    AppendShapeTriangles(ScaledCollisionShape(shape, place.Scale), corners);
    for (Vec3d& corner : corners)
        corner = place.Position + place.Rotation.RotateVector(corner);
    return corners;
}

bool IsWallToSound(std::span<const Vec3d> corners)
{
    Aabb3d bounds = Aabb3d::Empty();
    for (const Vec3d& corner : corners)
        bounds.ExpandToInclude(corner);
    const Vec3d size = bounds.Max - bounds.Min;
    return std::max({ size.X, size.Y, size.Z }) >= kSmallestWall;
}
} // namespace

std::vector<UnmovingCollider> CollectUnmovingColliders(const EditorDocument& document)
{
    std::vector<UnmovingCollider> unmoving;
    const EditorScene& scene = document.GetScene();
    const World& world = document.GetRegistry().Components;
    const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>();
    ForEachPlacedComponent<Collider>(document, [&](EntityId entity, const Collider& collider, const Transform3f& place) {
        if (collider.IsTrigger || scene.TryGetBrush(entity) != nullptr
            || world.TryGetIfRegistered<SoundBlocker>(entity) != nullptr || MovesOrHangsOnWhatMoves(scene, world, entity))
            return;
        std::vector<Vec3d> corners = CornersOf(collider.Shape, place);
        if (IsWallToSound(corners))
            unmoving.push_back({ .Corners = std::move(corners),
                                 .Surface = std::string(tags != nullptr ? tags->GetName(collider.SurfaceKind) : "") });
    });
    return unmoving;
}
