#include "properties/CollisionShapeProperties.h"

#include "handles/CollisionShapeHandles.h"
#include "properties/SettingProperties.h"

#include <algorithm>
#include <array>
#include <optional>

namespace
{
// Listed in the order somebody reaches for them.
constexpr std::array<std::string_view, 3> kShapes = { "Box", "Sphere", "Capsule" };
constexpr std::array<CollisionShapeType, 3> kShapeTypes = { CollisionShapeType::Box, CollisionShapeType::Sphere,
                                                            CollisionShapeType::Capsule };
constexpr float kSmallest = 0.001f; // metres
constexpr double kStep = 0.05;

std::size_t ShapeIndex(CollisionShapeType type)
{
    return static_cast<std::size_t>(std::ranges::find(kShapeTypes, type) - kShapeTypes.begin());
}

std::array<double, 3> Doubles(const Vec3d& value)
{
    return { value.X, value.Y, value.Z };
}

std::optional<Vec3d> ParseVec3(std::string_view value)
{
    const std::optional<std::vector<double>> parts = ParseVector(value, 3);
    if (!parts)
        return std::nullopt;
    return Vec3d(static_cast<float>((*parts)[0]), static_cast<float>((*parts)[1]), static_cast<float>((*parts)[2]));
}

// The same room in another kind, when the kind is switched by hand.
CollisionShape Reshaped(const CollisionShape& shape, CollisionShapeType type)
{
    Vec3d half = shape.HalfExtents;
    if (shape.Type == CollisionShapeType::Sphere)
        half = Vec3d(shape.Radius, shape.Radius, shape.Radius);
    else if (shape.Type == CollisionShapeType::Capsule)
        half = Vec3d(shape.Radius, shape.HalfHeight + shape.Radius, shape.Radius);
    CollisionShape reshaped = CollisionShapeIn(type, Aabb3d::FromCenterHalfExtent(shape.Center, half));
    reshaped.Orientation = shape.Orientation;
    return reshaped;
}

std::optional<Vec3d> ParseSize(std::string_view value)
{
    const std::optional<Vec3d> size = ParseVec3(value);
    return size && size->X > 0.0f && size->Y > 0.0f && size->Z > 0.0f ? size : std::nullopt;
}
} // namespace

CollisionShape CollisionShapeIn(CollisionShapeType type, const Aabb3d& bounds)
{
    const Vec3d half = bounds.HalfExtent();
    CollisionShape shape;
    switch (type)
    {
    case CollisionShapeType::Box:
        shape = CollisionShape::MakeBox(Vec3d(std::max(half.X, kSmallest), std::max(half.Y, kSmallest),
                                              std::max(half.Z, kSmallest)));
        break;
    case CollisionShapeType::Sphere:
        shape = CollisionShape::MakeSphere(std::max({ half.X, half.Y, half.Z, kSmallest }));
        break;
    case CollisionShapeType::Capsule:
    {
        const float radius = std::max({ half.X, half.Z, kSmallest });
        shape = CollisionShape::MakeCapsule(radius, std::max(half.Y - radius, 0.0f));
        break;
    }
    }
    shape.Center = bounds.Center();
    return shape;
}

std::vector<PropertyNode> CollisionShapeProperties(const CollisionShape& shape)
{
    std::vector<PropertyNode> nodes{ ChoiceProperty("shape", "Shape", kShapes, ShapeIndex(shape.Type)) };
    if (shape.Type == CollisionShapeType::Box)
    {
        const std::array<double, 3> size = Doubles(shape.HalfExtents * 2.0f);
        nodes.push_back(VectorProperty("size", "Size", size, "Width, height and depth, before anything scales it."));
    }
    else
        nodes.push_back(NumberProperty("radius", "Radius", shape.Radius, kSmallest, -1.0, kStep));
    if (shape.Type == CollisionShapeType::Capsule)
        nodes.push_back(NumberProperty("height", "Height", 2.0 * (shape.HalfHeight + shape.Radius), kSmallest, -1.0,
                                       kStep, "End to end, caps included."));
    const std::array<double, 3> offset = Doubles(shape.Center);
    nodes.push_back(VectorProperty("offset", "Offset", offset, "The shape's centre from where it is authored."));
    return nodes;
}

PropertyEditResult SetCollisionShapeProperty(CollisionShape& shape, std::string_view key, std::string_view value)
{
    if (key == "shape")
    {
        const std::optional<std::size_t> index = ParseChoice(value, kShapes);
        if (!index)
            return PropertyEditResult::Refused;
        if (kShapeTypes[*index] != shape.Type)
            shape = Reshaped(shape, kShapeTypes[*index]);
    }
    else if (key == "size" && shape.Type == CollisionShapeType::Box)
    {
        const std::optional<Vec3d> size = ParseSize(value);
        if (!size)
            return PropertyEditResult::Refused;
        shape.HalfExtents = *size * 0.5f;
    }
    else if (key == "radius" && shape.Type != CollisionShapeType::Box)
    {
        const std::optional<double> radius = ParseNumber(value, kSmallest);
        if (!radius)
            return PropertyEditResult::Refused;
        shape = WithPlacedRadius(shape, Vec3d::One(), static_cast<float>(std::max<double>(*radius, kSmallest)));
    }
    else if (key == "height" && shape.Type == CollisionShapeType::Capsule)
    {
        const std::optional<double> height = ParseNumber(value, kSmallest);
        if (!height)
            return PropertyEditResult::Refused;
        shape.HalfHeight = std::max(static_cast<float>(std::max<double>(*height, kSmallest)) * 0.5f - shape.Radius, 0.0f);
    }
    else if (key == "offset")
    {
        const std::optional<Vec3d> offset = ParseVec3(value);
        if (!offset)
            return PropertyEditResult::Refused;
        shape.Center = *offset;
    }
    else
        return PropertyEditResult::Gone;
    return PropertyEditResult::Applied;
}
