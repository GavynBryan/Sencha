#include "handles/CollisionShapeHandles.h"

#include "render/LineShapes.h"
#include "render/ShapeFills.h"

#include <algorithm>
#include <array>
#include <utility>

namespace
{
constexpr float kSmallestRadius = 0.025f;
constexpr float kSmallestThickness = 2.0f * kSmallestRadius;

// What the frame's scale multiplies each length of a shape turned as this one is by.
struct ShapeStretch
{
    float Radius = 1.0f;
    float HalfHeight = 1.0f;
    Vec3d HalfExtents = Vec3d::One();

    ShapeStretch(CollisionShape shape, const Vec3d& scale)
    {
        shape.Radius = 1.0f;
        shape.HalfHeight = 1.0f;
        shape.HalfExtents = Vec3d::One();
        const CollisionShape scaled = ScaledCollisionShape(shape, scale);
        Radius = scaled.Radius;
        HalfHeight = scaled.HalfHeight;
        HalfExtents = scaled.HalfExtents;
    }
};

// `moved` in metres of the world along a direction of the shape's own, in the frame it is authored in.
Vec3d InFrame(const CollisionShape& authored, const Vec3d& scale, const Vec3d& own, float moved)
{
    const Vec3d offset = authored.Orientation.RotateVector(own) * moved;
    return { offset.X / scale.X, offset.Y / scale.Y, offset.Z / scale.Z };
}

CollisionShape WithCapsuleEndMoved(CollisionShape authored, const Vec3d& scale, float end, float height)
{
    const ShapeStretch stretch(authored, scale);
    const float before = authored.HalfHeight * stretch.HalfHeight;
    const float after = std::max(height * 0.5f - authored.Radius * stretch.Radius, 0.0f);
    authored.Center += InFrame(authored, scale, Vec3d::Up(), end * (after - before));
    authored.HalfHeight = after / stretch.HalfHeight;
    return authored;
}

CollisionShape WithBoxFaceMoved(CollisionShape authored, const Vec3d& scale, int axis, float side, float thickness)
{
    const ShapeStretch stretch(authored, scale);
    const float before = authored.HalfExtents[axis] * stretch.HalfExtents[axis];
    const float after = thickness * 0.5f;
    Vec3d outward = Vec3d::Zero();
    outward[axis] = side;
    authored.Center += InFrame(authored, scale, outward, after - before);
    authored.HalfExtents[axis] = after / stretch.HalfExtents[axis];
    return authored;
}

AxisDistance AcrossFrom(const PlacedCollisionShape& placed, const Vec3d& outward, float half, float smallest)
{
    return { .Origin = placed.Centre - outward * half, .Axis = outward, .Value = half * 2.0f, .Smallest = smallest };
}

PlacedShapeHandle CapsuleEnd(const PlacedCollisionShape& placed, const Vec3d& scale, float end)
{
    const Vec3d outward = placed.Turn.RotateVector(Vec3d::Up()) * end;
    return { .Key = end > 0.0f ? "upper_end" : "lower_end",
             .Label = "Height",
             .Shape = AcrossFrom(placed, outward, placed.Shape.HalfHeight + placed.Shape.Radius,
                                 placed.Shape.Radius * 2.0f),
             .Reshape = [scale, end](const CollisionShape& before, float height) {
                 return WithCapsuleEndMoved(before, scale, end, height);
             } };
}

std::vector<PlacedShapeHandle> BoxFaces(const PlacedCollisionShape& placed, const Vec3d& scale)
{
    constexpr std::array<const char*, 3> kLabels{ "Width", "Height", "Depth" };
    constexpr std::array<const char*, 6> kKeys{ "left_face", "right_face", "lower_face", "upper_face", "front_face",
                                                "back_face" };
    std::vector<PlacedShapeHandle> faces;
    for (int face = 0; face < 6; ++face)
    {
        const int axis = face / 2;
        const float side = face % 2 == 0 ? -1.0f : 1.0f;
        Vec3d own = Vec3d::Zero();
        own[axis] = side;
        faces.push_back({ .Key = kKeys[static_cast<std::size_t>(face)],
                          .Label = kLabels[static_cast<std::size_t>(axis)],
                          .Shape = AcrossFrom(placed, placed.Turn.RotateVector(own), placed.Shape.HalfExtents[axis],
                                              kSmallestThickness),
                          .Reshape = [scale, axis, side](const CollisionShape& before, float thickness) {
                              return WithBoxFaceMoved(before, scale, axis, side, thickness);
                          } });
    }
    return faces;
}
} // namespace

CollisionShape WithPlacedRadius(CollisionShape authored, const Vec3d& scale, float radius)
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

PlacedCollisionShape PlaceCollisionShape(const CollisionShape& authored, const Transform3f& frame)
{
    const CollisionShape shape = ScaledCollisionShape(authored, frame.Scale);
    return { .Shape = shape,
             .Centre = frame.Position + frame.Rotation.RotateVector(shape.Center),
             .Turn = frame.Rotation * shape.Orientation };
}

void AppendCollisionShapeEdges(std::vector<EditorLineSegment>& lines, const PlacedCollisionShape& placed,
                               const Vec4& colour, float widthPx)
{
    if (placed.Shape.Type == CollisionShapeType::Box)
        AppendBoxEdges(lines, placed.Centre, placed.Turn, placed.Shape.HalfExtents, colour, widthPx);
    else
        AppendCapsuleEdges(lines, placed.Centre, placed.Turn, placed.Shape.Radius,
                           placed.Shape.Type == CollisionShapeType::Capsule ? placed.Shape.HalfHeight : 0.0f, colour,
                           widthPx);
}

void AppendCollisionShapeFill(std::vector<ColoredVertex>& triangles, const PlacedCollisionShape& placed,
                              const Vec3d& eye, const Vec4& colour)
{
    if (placed.Shape.Type == CollisionShapeType::Box)
        AppendBoxFill(triangles, placed.Centre, placed.Turn, placed.Shape.HalfExtents, eye, colour);
    else
        AppendCapsuleFill(triangles, placed.Centre, placed.Turn, placed.Shape.Radius,
                          placed.Shape.Type == CollisionShapeType::Capsule ? placed.Shape.HalfHeight : 0.0f, eye,
                          colour);
}

std::vector<PlacedShapeHandle> CollisionShapeHandles(const CollisionShape& authored, const Transform3f& frame)
{
    const Vec3d scale = frame.Scale;
    if (scale.X * scale.Y * scale.Z == 0.0f)
        return {};
    const PlacedCollisionShape placed = PlaceCollisionShape(authored, frame);
    if (authored.Type == CollisionShapeType::Box)
        return BoxFaces(placed, scale);
    PlacedShapeHandle radius{ .Key = "radius",
                              .Label = "Radius",
                              .Shape = RadiusRing{ .Centre = placed.Centre,
                                                   .Value = placed.Shape.Radius,
                                                   .Smallest = kSmallestRadius },
                              .Reshape = [scale](const CollisionShape& before, float metres) {
                                  return WithPlacedRadius(before, scale, metres);
                              } };
    if (authored.Type == CollisionShapeType::Sphere)
        return { std::move(radius) };
    radius.Shape = AxisRadius{ .Centre = placed.Centre,
                               .Axis = placed.Turn.RotateVector(Vec3d::Up()),
                               .Value = placed.Shape.Radius,
                               .Smallest = kSmallestRadius };
    return { CapsuleEnd(placed, scale, 1.0f), CapsuleEnd(placed, scale, -1.0f), std::move(radius) };
}
