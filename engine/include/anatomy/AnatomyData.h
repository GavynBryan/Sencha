#pragma once

#include <assets/data/DataAssetTypeRegistry.h>
#include <core/json/JsonValue.h>
#include <core/metadata/DataSchema.h>
#include <math/Vec.h>
#include <physics/BodyParts.h>
#include <physics/CollisionShape.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

inline constexpr std::string_view kAnatomyType = "anatomy";
inline constexpr std::size_t kMostAnatomyParts = 32;

enum class AnatomyJointKind : std::uint8_t
{
    Stiff,
    Hinge,
    Cone,
};

// How a part moves against what it hangs from. It turns about where its bone is, and zero is the bind pose.
struct AnatomyJoint
{
    AnatomyJointKind Kind = AnatomyJointKind::Stiff;
    Vec3d Axis = Vec3d::Up(); // unit, in the part's bone: a hinge's pin, or the middle of a cone
    float MinTurn = 0.0f;     // radians about the axis
    float MaxTurn = 0.0f;
    float Swing = 0.0f;       // radians a cone's axis may lean from the middle toward `Toward`, or away from it
    float SwingAcross = 0.0f; // and square to that
    Vec3d Toward = Vec3d::Right(); // unit, in the part's bone and square to the axis

    bool operator==(const AnatomyJoint&) const = default;
};
// What `Toward` is of a cone about this axis that does not say.
[[nodiscard]] Vec3d PlainTowardOf(const Vec3d& axis);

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

struct AnatomyData
{
    std::string SkeletonPath;
    float Mass = 80.0f; // kilograms, of the whole character
    std::vector<AnatomyPart> Parts;
};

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
};

// Why the game would refuse a body.
struct AnatomyFault
{
    AnatomyFaultKind Kind{};
    std::optional<std::size_t> Part; // of AnatomyData::Parts; none of the body as a whole
    std::string Text;                // of a part, what follows its name: "has no shape for a shot to strike"
    std::string Field;               // of the asset's data: "$.data.parts[1].shapes"
};
// Everything wrong with it, one for each part at the most. None is what makes it load.
[[nodiscard]] std::vector<AnatomyFault> FaultsOf(const AnatomyData& anatomy);

void RegisterAnatomyData(DataAssetTypeRegistry& types, DataSchemaRegistry& schemas);
void UnregisterAnatomyData(DataAssetTypeRegistry& types, DataSchemaRegistry& schemas);
