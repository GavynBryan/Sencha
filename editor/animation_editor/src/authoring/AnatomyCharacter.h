#pragma once

#include "authoring/AnatomyBends.h"
#include "authoring/AnatomyFit.h"

#include <anim/Skeleton.h>
#include <math/geometry/3d/Transform3d.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

struct AnimationClipData;

// The smallest part each step of a guess allows, from few parts to many.
inline constexpr std::array<float, 5> kFinenessSteps{ 0.3f, 0.17f, 0.12f, 0.08f, 0.05f };
inline constexpr std::size_t kUsualFineness = 2;

// A character without its anatomy: what an anatomy for it is fitted to and judged by.
struct AnatomyCharacter
{
    SkeletonData Skeleton;
    std::vector<Transform3f> Bound; // BoundJoints of the skeleton
    std::vector<Vec3d> UnitsPerMetre;
    BoundFlesh Flesh;
    std::vector<std::string> PartNames; // PartNamesOf
    PosedMoments Moments;
    // One for each of kFinenessSteps.
    std::vector<AnatomyFit> Fits;
};

[[nodiscard]] AnatomyCharacter MakeAnatomyCharacter(SkeletonData skeleton, BoundFlesh flesh,
                                                    std::span<const AnimationClipData* const> clips);

// The guess at one fineness, its joints with it, in which these bones are parts of their own.
[[nodiscard]] AnatomyFit GuessWith(const AnatomyCharacter& character, std::size_t fineness,
                                   std::vector<std::uint16_t> apart);
