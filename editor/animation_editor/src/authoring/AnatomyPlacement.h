#pragma once

#include "authoring/AnatomyBends.h"

#include <math/Mat.h>
#include <math/geometry/3d/Ray3d.h>
#include <math/geometry/3d/Transform3d.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

struct AnatomyCharacter;
struct AnatomyReading;

// A character in one pose, `Model` having each joint's place in the world.
struct PosedCharacter
{
    const AnatomyCharacter& Character;
    std::span<const Mat4> Model;

    // Where a part on this bone is measured from, in metres.
    [[nodiscard]] Transform3f BoneFrame(std::uint16_t bone) const;
};

// A part's joint in the world. Everything about it is measured from Rest, the turn its bone would have now were it
// held as in the bind pose.
struct PlacedJoint
{
    Vec3d Centre;
    Quatf Rest;
    Vec3d Axis;
    // Across the axis: the way a cone is as wide as its swing, or where a hinge's part lies at no turn.
    Vec3d Zero;
    Vec3d Lies;        // where it lies now
    float Turn = 0.0f; // now, about the axis
    Vec3d Scale = Vec3d::One(); // of the bone's frame
    // Of the part's first shape, in metres: how far it goes from the joint along itself, and how thick it is.
    float Reach = 0.0f;
    float Girth = 0.0f;
};
// None for a part that is held by nothing, or by one the skeleton has no bone for.
[[nodiscard]] std::optional<PlacedJoint> PlaceJoint(const PosedCharacter& posed, const AnatomyReading& reading,
                                                    std::size_t part);

struct AnatomyHit
{
    enum class Kind : std::uint8_t
    {
        Part,  // of the body
        Guess, // of the guess, one of its ghosts
        Flesh, // of nothing yet: a bone of the skeleton
    };
    Kind What = Kind::Part;
    std::size_t Index = 0;

    bool operator==(const AnatomyHit&) const = default;
};
// Of a part's shapes, those the ray meets, the nearest first.
[[nodiscard]] std::vector<std::size_t> ShapesUnder(const PosedCharacter& posed, const AnatomyReading& reading,
                                                   const Ray3d& ray, std::size_t part);
// The nearest part the ray meets but this one.
[[nodiscard]] std::optional<std::size_t> OtherPartUnder(const PosedCharacter& posed, const AnatomyReading& reading,
                                                        const Ray3d& ray, std::size_t butNot);
// The nearest part or ghost the ray meets, else the flesh nearest it.
[[nodiscard]] std::optional<AnatomyHit> HitOnBody(const PosedCharacter& posed, const AnatomyReading& reading,
                                               const Ray3d& ray);
