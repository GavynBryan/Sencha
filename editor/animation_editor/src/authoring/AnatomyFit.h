#pragma once

#include <anatomy/AnatomyData.h>
#include <math/Vec.h>
#include <math/geometry/3d/Transform3d.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

struct SkeletonData;
struct SkinnedMeshData;

// Points spread evenly over a mesh's skin as its skeleton is bound to it, in metres in the model's space. Not its
// vertices: a spike modelled finely would count for more than the limb it stands on.
struct BoundFlesh
{
    std::vector<Vec3d> Positions;
    // Of each point, the joint that moves it most.
    std::vector<std::uint16_t> Joints;

    // Of the box around it, its longest side.
    [[nodiscard]] float Size() const;
};
[[nodiscard]] BoundFlesh FleshOf(const SkinnedMeshData& mesh);

// Where each joint is in the bind pose, in metres and without the scale its export left on it.
[[nodiscard]] std::vector<Transform3f> BoundJoints(const SkeletonData& skeleton);

struct AnatomyGuess
{
    std::string Name{}; // NameGuesses gives it
    std::uint16_t Bone = 0;
    CollisionShape Shape{};
    AnatomyJoint Joint{};
    std::int16_t HangsFrom = kHangsFromNothing; // of AnatomyFit::Parts
    // Its bone comes from no other part's, so it hangs from the one its flesh is nearest to.
    bool AgainstSkeleton = false;
    float Covered = 0.0f; // of its own points, the share within kFitSlack of the shape
    // One shape follows its flesh poorly, and two do clearly better: a limb with a bend in it.
    bool BetterInTwo = false;
    std::vector<std::uint32_t> Points{}; // of BoundFlesh
};

struct AnatomyFit
{
    std::vector<AnatomyGuess> Parts;

    [[nodiscard]] std::optional<std::size_t> PartOn(std::uint16_t bone) const;
};

inline constexpr float kFitSlack = 0.03f; // metres

struct AnatomyFitSettings
{
    // A bone whose flesh is shorter than this share of the mesh is part of the one it comes from.
    float SmallestPart = 0.17f;
    // Bones that are parts of their own however small.
    std::vector<std::uint16_t> Apart{};
};

// The parts a mesh suggests, at most kMostAnatomyParts: past that the smallest go into what they come from. One hangs
// from nothing, and the rest from each other in the end from it.
[[nodiscard]] AnatomyFit FitAnatomy(const BoundFlesh& flesh, const SkeletonData& skeleton,
                                    const AnatomyFitSettings& settings);

// The points cut in half across their longest way and a shape fitted to each, for a limb one shape cannot follow. None
// where there is too little flesh to halve.
[[nodiscard]] std::optional<std::array<CollisionShape, 2>> FitInTwo(const BoundFlesh& flesh,
                                                                    const std::vector<std::uint32_t>& points,
                                                                    const Transform3f& bone);
