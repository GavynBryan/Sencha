#pragma once

#include <anatomy/AnatomyData.h>
#include <anim/AnimPredicate.h>
#include <math/Quat.h>
#include <math/Vec.h>
#include <math/geometry/3d/JointRange.h>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

struct AnatomyBoundShape;
struct SkeletonData;

struct AnatomyBoundBend
{
    std::uint16_t Joint = 0;
    std::uint16_t Holder = 0; // the joint of the part it hangs from
    Quatf Rest{};               // against the holder, as bound
    JointRange Range{};
};

// A joint that a limb moves otherwise than what the skeleton parents it to, so what is written of it changes. Moves are
// counted from one, a move for each bend, and zero is not to move.
struct AnatomyLimbSeam
{
    std::uint16_t Joint = 0;
    std::int16_t Parent = -1;
    std::uint8_t Move = 0;
    std::uint8_t ParentMove = 0;
    bool TurnsInPlace = false; // on its parent, as a knee does
};

struct AnatomyBoundLimb
{
    std::string Name{};
    std::uint32_t Key = 0; // NameWireKey of it
    AnatomyLimbUse Does = AnatomyLimbUse::None;
    AnimPredicateDecl When{};
    std::string WhenField{}; // of the asset's data
    // From the body outward. A foot's own joint is the third, where it is not stiff.
    std::vector<AnatomyBoundBend> Bends{};
    std::uint16_t Tip = 0;
    Vec3d TipMiddle{}; // of its shapes, in the tip's joint
    Vec3d Facing{};    // what is ahead of the character in the bind pose, in the tip's joint
    float Length = 0.0f; // from the first bend to where the tip is put, in the bind pose
    std::uint16_t FirstTipShape = 0; // of AnatomyBinding::Shapes
    std::uint16_t TipShapes = 0;
    std::vector<AnatomyLimbSeam> Seams{};
    bool HangsFromAnother = false; // a limb before it moves what holds it
};

// Those of the anatomy's limbs whose bones were all found, each after every limb it hangs from. `joints` has the joint
// of each part, or AnatomyBinding::kNoJoint. `unturnable` is given the names of those left out because turning cannot
// pose a joint of theirs, one bound mirrored or scaled unevenly.
[[nodiscard]] std::vector<AnatomyBoundLimb> BindAnatomyLimbs(const AnatomyData& anatomy, const SkeletonData& skeleton,
                                                             std::span<const std::uint16_t> joints,
                                                             std::span<const AnatomyBoundShape> shapes,
                                                             std::vector<std::string>& unturnable);
