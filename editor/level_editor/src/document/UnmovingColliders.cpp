#include "UnmovingColliders.h"

#include "EditorDocument.h"
#include "PlacedComponents.h"

#include <attributes/AttributeSet.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <physics/CollisionProfiles.h>
#include <physics/CollisionShapeTriangles.h>
#include <physics/PhysicsTypes.h>
#include <physics/components/CharacterController.h>
#include <physics/components/Collider.h>
#include <physics/components/RigidBody.h>
#include <spatial/acoustic/SoundBlocker.h>
#include <world/registry/Registry.h>

#include <algorithm>
#include <cstddef>
#include <utility>

namespace
{
// Metres along its longest side. Sound goes round less than this almost as if it were not there, and each one costs
// the bake as many cells as a wall does.
constexpr float kSmallestWall = 0.75f;

bool MayGo(const World& world, EntityId entity)
{
    const RigidBody* const body = world.TryGet<RigidBody>(entity);
    return (body != nullptr && body->Motion != BodyMotion::Static) || world.HasComponent<AttributeSet>(entity)
        || world.HasComponent<CharacterController>(entity);
}

bool MayGoOrHangsOnWhatMay(const EditorScene& scene, const World& world, EntityId entity)
{
    // As many as there are entities is a cycle, in damaged parentage.
    for (std::size_t remaining = world.EntityCount(); entity.IsValid() && remaining > 0; --remaining)
    {
        if (MayGo(world, entity))
            return true;
        entity = scene.GetParent(entity);
    }
    return false;
}

// What lets shots by, such as a clip that only stops characters, is nothing to hear either.
bool StopsShots(const World& world, const Collider& collider)
{
    return FiltersMeet(CollisionProfilesOf(world).FilterOr(collider.Profile, kWorldCollision), kShotQuery);
}

float LongestSide(CollisionShape shape)
{
    shape.Center = Vec3d::Zero();
    shape.Orientation = Quatf::Identity();
    return 2.0f
        * std::max({ CollisionShapeReach(shape, Vec3d::Right()), CollisionShapeReach(shape, Vec3d::Up()),
                     CollisionShapeReach(shape, Vec3d::Forward()) });
}

std::vector<Vec3d> CornersOf(const CollisionShape& shape, const Transform3f& place)
{
    std::vector<Vec3d> corners;
    AppendShapeTriangles(shape, corners);
    for (Vec3d& corner : corners)
        corner = place.Position + place.Rotation.RotateVector(corner);
    return corners;
}
} // namespace

std::vector<UnmovingCollider> CollectUnmovingColliders(const EditorDocument& document)
{
    std::vector<UnmovingCollider> unmoving;
    const EditorScene& scene = document.GetScene();
    const World& world = document.GetRegistry().Components;
    const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>();
    ForEachPlacedComponent<Collider>(document, [&](EntityId entity, const Collider& collider, const Transform3f& place) {
        if (collider.IsTrigger || !StopsShots(world, collider) || scene.TryGetBrush(entity) != nullptr
            || world.HasComponent<SoundBlocker>(entity) || MayGoOrHangsOnWhatMay(scene, world, entity))
            return;
        const CollisionShape shape = ScaledCollisionShape(collider.Shape, place.Scale);
        if (LongestSide(shape) < kSmallestWall)
            return;
        unmoving.push_back({ .Corners = CornersOf(shape, place),
                             .Surface = std::string(tags != nullptr ? tags->GetName(collider.SurfaceKind) : "") });
    });
    return unmoving;
}
