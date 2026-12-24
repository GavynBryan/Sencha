#pragma once

// Internal Jolt-side header: the shape of a body made of parts, each of which a pose moves and scales.

#include <Jolt/Jolt.h>

#include <Jolt/Core/Reference.h>
#include <Jolt/Physics/Collision/Shape/MutableCompoundShape.h>

#include <physics/BodyParts.h>

#include <span>
#include <vector>

class PosedParts
{
public:
    explicit PosedParts(std::span<const BodyPart> parts);

    // One place for each part, in the body's space. Its body must be locked for writing, if it has one.
    void Place(std::span<const Transform3f> places);

    [[nodiscard]] std::size_t Count() const { return Parts.size(); }
    [[nodiscard]] const JPH::Shape& Shape() const { return *Compound; }

private:
    struct Part
    {
        CollisionShape Unscaled;
        CollisionShape Scaled;
        Vec3d Scale;
    };

    // Made empty and added to, so its centre of mass is the body's origin and stays there.
    JPH::Ref<JPH::MutableCompoundShape> Compound = new JPH::MutableCompoundShape;
    std::vector<Part> Parts;
};

// Of the part struck; none on a body that is not made of parts.
[[nodiscard]] GameplayTagId RegionOf(const JPH::Shape& shape, const JPH::SubShapeID& struck);
