#pragma once

#include <anatomy/AnatomyData.h>
#include <math/Quat.h>
#include <math/geometry/3d/Transform3d.h>

#include <span>
#include <string>
#include <string_view>
#include <vector>

struct AnatomyFit;
struct BoundFlesh;
struct SkeletonData;

// What a part on each bone is called: as the bone is, or where its own name says nothing by its place in the usual fit,
// or in the finest, or by a number where it has none. The two of a pair share it.
[[nodiscard]] std::vector<std::string> PartNamesOf(const AnatomyFit& usual, const AnatomyFit& finest,
                                                   const BoundFlesh& flesh, const SkeletonData& skeleton,
                                                   std::span<const Transform3f> bound);
void NameGuesses(AnatomyFit& fit, std::span<const std::string> ofBones);

// A part's name as somebody says it: "shin_l" is "left shin".
[[nodiscard]] std::string SpokenPartName(std::string_view name);
// Several of them: "left and right shin", or "left shin, head and chest".
[[nodiscard]] std::string SpokenPartNames(std::span<const std::string> names);
// The other way: "Left shin", and "shin_l" itself, are "shin_l". Empty for one with no letter or digit.
[[nodiscard]] std::string PartNameFrom(std::string_view spoken);
// "shin_r" for "shin_l", and the other way; a name with no side as it is.
[[nodiscard]] std::string OtherSideName(std::string_view name);

// The way each of a cone's widths leans, in words of the character: two that differ.
struct LeanNames
{
    std::string_view Toward = "forward and back";
    std::string_view Across = "side to side";
};
// `boundBone` is how the joint's bone is turned in the bind pose, the character facing the engine's forward.
[[nodiscard]] LeanNames LeanNamesOf(const Quatf& boundBone, const AnatomyJoint& joint);
