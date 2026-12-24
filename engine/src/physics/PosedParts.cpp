#include "PosedParts.h"

#include "PhysicsWorldImpl.h"

#include <Jolt/Physics/Collision/Shape/EmptyShape.h>

#include <array>
#include <cassert>
#include <cmath>

namespace
{
// Blending poses rounds a scale of one, and a part is made anew for each scale it has.
constexpr float kLeastChangeOfScale = 1.0e-3f;

struct PlaceInBody
{
    JPH::Vec3 Position;
    JPH::Quat Rotation;
};

// The part's own centre and turn are in its place, so that what the backend holds is the bare primitive.
PlaceInBody PlaceOf(const CollisionShape& shape, const Transform3f& place)
{
    const Quatf rotation = place.Rotation.Normalized();
    return { .Position = ToJph(place.Position + rotation.RotateVector(shape.Center)),
             .Rotation = ToJph((rotation * shape.Orientation).Normalized()) };
}

// A part scaled down to nothing is there and struck by nothing.
JPH::ShapeRefC PrimitiveOf(CollisionShape shape)
{
    shape.Center = Vec3d::Zero();
    shape.Orientation = Quatf::Identity();
    const JPH::ShapeRefC made = BuildShape(shape);
    return made != nullptr ? made : JPH::ShapeRefC(new JPH::EmptyShape);
}

bool ScaleDiffers(const Vec3d& a, const Vec3d& b)
{
    return std::abs(a.X - b.X) > kLeastChangeOfScale || std::abs(a.Y - b.Y) > kLeastChangeOfScale
        || std::abs(a.Z - b.Z) > kLeastChangeOfScale;
}
} // namespace

PosedParts::PosedParts(std::span<const BodyPart> parts)
{
    Parts.reserve(parts.size());
    for (const BodyPart& part : parts)
    {
        const CollisionShape scaled = ScaledCollisionShape(part.Shape, part.Place.Scale);
        const PlaceInBody at = PlaceOf(scaled, part.Place);
        Compound->AddShape(at.Position, at.Rotation, PrimitiveOf(scaled), part.Region.Value);
        Parts.push_back({ .Unscaled = part.Shape, .Scaled = scaled, .Scale = part.Place.Scale });
    }
}

void PosedParts::Place(std::span<const Transform3f> places)
{
    assert(places.size() == Parts.size());
    std::array<PlaceInBody, kMostBodyParts> at;
    for (std::size_t i = 0; i < places.size(); ++i)
    {
        Part& part = Parts[i];
        const bool rescaled = ScaleDiffers(places[i].Scale, part.Scale);
        if (rescaled)
        {
            part.Scale = places[i].Scale;
            part.Scaled = ScaledCollisionShape(part.Unscaled, part.Scale);
        }
        at[i] = PlaceOf(part.Scaled, places[i]);
        if (rescaled)
            Compound->ModifyShape(static_cast<JPH::uint>(i), at[i].Position, at[i].Rotation, PrimitiveOf(part.Scaled));
    }
    Compound->ModifyShapes(0, static_cast<JPH::uint>(places.size()), &at[0].Position, &at[0].Rotation,
                           sizeof(PlaceInBody), sizeof(PlaceInBody));
}

GameplayTagId RegionOf(const JPH::Shape& shape, const JPH::SubShapeID& struck)
{
    if (shape.GetSubType() != JPH::EShapeSubType::MutableCompound)
        return {};
    const auto& parts = static_cast<const JPH::MutableCompoundShape&>(shape);
    JPH::SubShapeID withinPart;
    return GameplayTagId{ parts.GetCompoundUserData(parts.GetSubShapeIndexFromID(struck, withinPart)) };
}
