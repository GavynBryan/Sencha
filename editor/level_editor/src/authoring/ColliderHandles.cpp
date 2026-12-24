#include "authoring/ColliderHandles.h"

#include "authoring/EntityValueTransaction.h"

#include <physics/components/Collider.h>

#include <algorithm>
#include <memory>
#include <string>
#include <utility>

namespace
{
// Metres in the level: half what a box's faces keep between them.
constexpr float kSmallestRadius = 0.025f;

// What the entity's scale multiplies each length of a shape turned as this one is by.
struct ShapeStretch
{
    float Radius = 1.0f;
    float HalfHeight = 1.0f;

    ShapeStretch(CollisionShape shape, const Vec3d& scale)
    {
        shape.Radius = 1.0f;
        shape.HalfHeight = 1.0f;
        const CollisionShape scaled = ScaledCollisionShape(shape, scale);
        Radius = scaled.Radius;
        HalfHeight = scaled.HalfHeight;
    }
};

using ShapeTransaction = EntityValueTransaction<float, CollisionShape>;

ValueHandle ShapeHandle(const EditorComponentContext& context, const Collider& collider, std::string key,
                        std::string label, HandleShape shape, ShapeTransaction::StateFromFn reshape)
{
    return { .Key = std::move(key),
             .Label = std::move(label),
             .Shape = std::move(shape),
             .BeginEdit = [context, before = collider.Shape, reshape = std::move(reshape)] {
                 return std::make_unique<ShapeTransaction>(context, before, reshape, WriteColliderShape);
             } };
}

ValueHandle CapsuleEndHandle(const EditorComponentContext& context, const Collider& collider,
                             const PlacedCollisionShape& placed, float end)
{
    const Vec3d outward = placed.Turn.RotateVector(Vec3d::Up()) * end;
    const float half = placed.Shape.HalfHeight + placed.Shape.Radius;
    return ShapeHandle(context, collider, end > 0.0f ? "collider:upper_end" : "collider:lower_end", "Height",
                       AxisDistance{ .Origin = placed.Centre - outward * half,
                                     .Axis = outward,
                                     .Value = half * 2.0f,
                                     .Smallest = placed.Shape.Radius * 2.0f },
                       [scale = context.Transform.Scale, end](const CollisionShape& before, float height) {
                           return WithCapsuleEndMoved(before, scale, end, height);
                       });
}
} // namespace

PlacedCollisionShape PlaceCollisionShape(const CollisionShape& authored, const Transform3f& entity)
{
    const CollisionShape shape = ScaledCollisionShape(authored, entity.Scale);
    return { .Shape = shape,
             .Centre = entity.Position + entity.Rotation.RotateVector(shape.Center),
             .Turn = entity.Rotation * shape.Orientation };
}

CollisionShape WithRadiusInLevel(CollisionShape authored, const Vec3d& scale, float radius)
{
    const ShapeStretch stretch(authored, scale);
    if (authored.Type == CollisionShapeType::Capsule)
    {
        const float half = authored.HalfHeight * stretch.HalfHeight + authored.Radius * stretch.Radius;
        authored.HalfHeight = std::max(half - radius, 0.0f) / stretch.HalfHeight;
    }
    authored.Radius = radius / stretch.Radius;
    return authored;
}

CollisionShape WithCapsuleEndMoved(CollisionShape authored, const Vec3d& scale, float end, float height)
{
    const ShapeStretch stretch(authored, scale);
    const float before = authored.HalfHeight * stretch.HalfHeight;
    const float after = std::max(height * 0.5f - authored.Radius * stretch.Radius, 0.0f);
    const Vec3d moved = authored.Orientation.RotateVector(Vec3d::Up()) * (end * (after - before));
    authored.Center += Vec3d(moved.X / scale.X, moved.Y / scale.Y, moved.Z / scale.Z);
    authored.HalfHeight = after / stretch.HalfHeight;
    return authored;
}

void WriteColliderShape(EditorScene& scene, EntityId entity, const CollisionShape& shape)
{
    if (Collider* collider = scene.GetRegistry().Components.TryGet<Collider>(entity))
        collider->Shape = shape;
}

std::vector<ValueHandle> ColliderHandles(const EditorComponentContext& context, const Collider& collider)
{
    const Vec3d scale = context.Transform.Scale;
    if (collider.Shape.Type == CollisionShapeType::Box || scale.X * scale.Y * scale.Z == 0.0f)
        return {};
    const PlacedCollisionShape placed = PlaceCollisionShape(collider.Shape, context.Transform);
    const auto radius = [&](HandleShape shape) {
        return ShapeHandle(context, collider, "collider:radius", "Radius", std::move(shape),
                           [scale](const CollisionShape& before, float metres) {
                               return WithRadiusInLevel(before, scale, metres);
                           });
    };
    if (collider.Shape.Type == CollisionShapeType::Sphere)
        return { radius(RadiusRing{
            .Centre = placed.Centre, .Value = placed.Shape.Radius, .Smallest = kSmallestRadius }) };
    return { CapsuleEndHandle(context, collider, placed, 1.0f), CapsuleEndHandle(context, collider, placed, -1.0f),
             radius(AxisRadius{ .Centre = placed.Centre,
                                .Axis = placed.Turn.RotateVector(Vec3d::Up()),
                                .Value = placed.Shape.Radius,
                                .Smallest = kSmallestRadius }) };
}
