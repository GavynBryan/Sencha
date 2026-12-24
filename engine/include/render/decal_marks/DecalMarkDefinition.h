#pragma once

#include <assets/data/DataAssetHandle.h>
#include <authored/AuthoredAnnotations.h>
#include <core/metadata/EnumSchema.h>
#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <render/decal_marks/DecalMarkPriority.h>

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

class DataAssetCache;
class DecalMarks;
class MaterialCache;
struct DecalBox;

inline constexpr std::string_view kDecalMarkType = "decal.mark";

// A kind of mark play leaves on a surface: a bullet hole, a scorch, a splat. Docs: docs/renderer/decals.md, "Marks".
struct SENCHA_DATA_TYPE("decal.mark", 1)
       SENCHA_LABEL("Mark")
       SENCHA_DESCRIPTION("What play leaves on a surface: a bullet hole, a scorch, a splat.")
DecalMarkDefinition
{
    SENCHA_FIELD("material") SENCHA_LABEL("Material")
    SENCHA_TOOLTIP("Drawn on the surface. Its blending has to be Decal.")
    SENCHA_ASSET(Material)
    std::string Material{};

    SENCHA_FIELD("columns") SENCHA_LABEL("Columns")
    SENCHA_TOOLTIP("Pictures side by side in the material's textures. Each mark takes one of them all at random.")
    SENCHA_RANGE(1, 16) SENCHA_OPTIONAL
    std::int32_t Columns = 1;

    SENCHA_FIELD("rows") SENCHA_LABEL("Rows") SENCHA_TOOLTIP("Pictures above one another in the material's textures.")
    SENCHA_RANGE(1, 16) SENCHA_OPTIONAL
    std::int32_t Rows = 1;

    SENCHA_FIELD("smallest") SENCHA_LABEL("Smallest")
    SENCHA_TOOLTIP("The side of the picture. Each mark is somewhere between the smallest and the largest.")
    SENCHA_UNITS("m") SENCHA_MIN(0.001) SENCHA_OPTIONAL
    float SmallestSize = 0.1f;

    SENCHA_FIELD("largest") SENCHA_LABEL("Largest") SENCHA_UNITS("m") SENCHA_MIN(0.001) SENCHA_OPTIONAL
    float LargestSize = 0.1f;

    SENCHA_FIELD("depth") SENCHA_LABEL("Depth")
    SENCHA_TOOLTIP("How far in front of and behind the point struck a surface may lie and still take it, together. "
                   "A splat that should reach round a corner needs more than a bullet hole.")
    SENCHA_UNITS("m") SENCHA_MIN(0.001) SENCHA_OPTIONAL
    float Depth = 0.1f;

    SENCHA_FIELD("roll") SENCHA_LABEL("Roll")
    SENCHA_TOOLTIP("Turned at random by up to this much either way. Zero keeps the picture upright, 180 is any way up.")
    SENCHA_UNITS("deg") SENCHA_RANGE(0, 180) SENCHA_OPTIONAL
    float RollDegrees = 180.0f;

    SENCHA_FIELD("lifetime") SENCHA_LABEL("Lifetime")
    SENCHA_TOOLTIP("How long it stays before it begins to fade. Zero keeps it until it makes room for a newer one.")
    SENCHA_UNITS("s") SENCHA_MIN(0) SENCHA_OPTIONAL
    float LifetimeSeconds = 0.0f;

    SENCHA_FIELD("fade") SENCHA_LABEL("Fade")
    SENCHA_TOOLTIP("How long it takes to go once its lifetime is over.")
    SENCHA_UNITS("s") SENCHA_MIN(0) SENCHA_OPTIONAL
    float FadeSeconds = 0.0f;

    // Refuses a smallest size above the largest.
    static std::string Finish(DecalMarkDefinition& mark);
};

// Where one is left. A normal points out of the surface and has length one.
struct DecalMarkPlace
{
    Vec3d Point;
    Vec3d Normal = Vec3d::Up();
    EntityId Target;        // what was struck, or none
    std::uint64_t Seed = 0; // the same one picks the same picture, size and roll on every machine
    float Scale = 1.0f;     // of the size
    DecalMarkPriority Priority = DecalMarkPriority::Wanted;
};

[[nodiscard]] DecalBox DecalBoxOfMark(const DecalMarkDefinition& mark, const DecalMarkPlace& place);

enum class DecalMarkAnswer : std::uint8_t
{
    Queued, // it lands at the next frame that has room for it
    TooManyWaiting,
    NotAMark,
    NotADecalMaterial,
};

template <>
struct EnumSchema<DecalMarkAnswer>
{
    static constexpr std::array Values = {
        EnumValue{ DecalMarkAnswer::Queued, "queued", "Queued" },
        EnumValue{ DecalMarkAnswer::TooManyWaiting, "too_many_waiting", "Too many waiting",
                   "too many marks wait to land already" },
        EnumValue{ DecalMarkAnswer::NotAMark, "not_a_mark", "Not a mark", "it is not a decal.mark that is loaded" },
        EnumValue{ DecalMarkAnswer::NotADecalMaterial, "not_a_decal_material", "Not a decal material",
                   "its material is not a decal's, or is not loaded" },
    };
};

// Leaves one of the decal.mark `definition`, or of the one at `path`, which has to be loaded.
[[nodiscard]] DecalMarkAnswer LeaveDecalMark(DecalMarks& marks, MaterialCache& materials,
                                             const DataAssetCache& definitions, DataAssetHandle definition,
                                             const DecalMarkPlace& place);
[[nodiscard]] DecalMarkAnswer LeaveDecalMark(DecalMarks& marks, MaterialCache& materials,
                                             const DataAssetCache& definitions, std::string_view path,
                                             const DecalMarkPlace& place);

#if !defined(SENCHA_CODEGEN)
#  include <render/decal_marks/DecalMarkDefinition.sencha.h>
#endif
