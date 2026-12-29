#pragma once

#include <anim/AnimPredicate.h>
#include <assets/data/DataAssetTypeRegistry.h>
#include <core/json/JsonValue.h>
#include <core/metadata/DataSchema.h>
#include <math/geometry/3d/JointRange.h>
#include <physics/BodyParts.h>
#include <physics/CollisionShape.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

inline constexpr std::string_view kAnatomyType = "anatomy";
inline constexpr std::size_t kMostAnatomyParts = 32;
inline constexpr std::size_t kMostAnatomyLimbs = 12;

// How a part moves against what it hangs from. It turns about where its bone is, and zero is the bind pose.
using AnatomyJoint = JointRange;
using AnatomyJointKind = JointRangeKind;

struct AnatomyShape
{
    CollisionShape Shape; // in the part's bone, in metres
    std::string Region;   // a gameplay tag; empty names none
};

inline constexpr std::int16_t kHangsFromNothing = -1;

struct AnatomyPart
{
    std::string Name;
    std::string Bone;
    std::int16_t HangsFrom = kHangsFromNothing; // of AnatomyData::Parts
    AnatomyJoint Joint;
    std::vector<AnatomyShape> Shapes{};
};

enum class AnatomyLimbUse : std::uint8_t
{
    None,
    Plants,  // finds the ground under its tip
    Reaches, // brings its tip to a point
    Looks,   // turns its tip to face a point
};

// Parts in a row that turn together to put the last of them somewhere.
struct AnatomyLimb
{
    std::string Name{};
    AnatomyLimbUse Does = AnatomyLimbUse::None;
    std::string Tip{};  // a part's name
    std::string From{}; // the first part that turns; empty for the nearest that will do
    AnimPredicateDecl When{}; // of the facts of whichever rig names the anatomy
};

struct AnatomyData
{
    std::string SkeletonPath{};
    float Mass = 80.0f; // kilograms, of the whole character
    std::vector<AnatomyPart> Parts{};
    std::vector<AnatomyLimb> Limbs{};
};

// Whether `part` is `above` or hangs from it, through any others.
[[nodiscard]] bool HangsUnder(const AnatomyData& body, std::size_t part, std::size_t above);

// The parts from the first a limb turns down to its tip, as places in AnatomyData::Parts. Empty where the tip is no part
// or does not hang from the first.
[[nodiscard]] std::vector<std::uint16_t> PartsOfLimb(const AnatomyData& anatomy, const AnatomyLimb& limb);
// Those of them that turn to put the tip where it goes: of a leg or an arm two, and never the tip.
[[nodiscard]] std::vector<std::uint16_t> BendsOfLimb(const AnatomyData& anatomy, const AnatomyLimb& limb,
                                                     std::span<const std::uint16_t> parts);

// The body as an asset's `data` writes it, sound or not: what nobody wrote is at its default, and a part that hangs from
// a name no part has hangs from nothing.
[[nodiscard]] AnatomyData ReadAnatomy(const JsonValue& data);

enum class AnatomyFaultKind : std::uint8_t
{
    Skeleton,
    Weight,
    NoParts,
    Room,
    Name,
    Bone,
    Shape,
    Region,
    Joint,
    Loose, // hangs from nothing, as another part does already
    Ring,
    Limb,
};

// Why the game would refuse a body.
struct AnatomyFault
{
    AnatomyFaultKind Kind{};
    std::optional<std::size_t> Part; // of AnatomyData::Parts; none of the body as a whole
    std::string Text;                // of a part, what follows its name: "has no shape for a shot to strike"
    std::string Field;               // of the asset's data: "$.data.parts[1].shapes"
};
// Everything wrong with it, one for each part and each limb at the most. None is what makes it load.
[[nodiscard]] std::vector<AnatomyFault> FaultsOf(const AnatomyData& anatomy);

void RegisterAnatomyData(DataAssetTypeRegistry& types, DataSchemaRegistry& schemas);
void UnregisterAnatomyData(DataAssetTypeRegistry& types, DataSchemaRegistry& schemas);
