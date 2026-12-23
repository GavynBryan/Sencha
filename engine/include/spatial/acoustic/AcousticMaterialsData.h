#pragma once

#include <authored/AuthoredAnnotations.h>

#include <string>
#include <string_view>
#include <vector>

inline constexpr std::string_view kAcousticMaterialsType = "acoustic.materials";

// What an ordinary wall does: bare plaster, brick and boards, with a few things standing about.
struct AcousticMaterial
{
    float Absorbs = 0.1f;      // share of what meets it
    float AbsorbsHighs = 0.2f;
    float DecibelsPerSolid = 12.0f;
    float DecibelsPerMetre = 25.0f;
};

struct SENCHA_RECORD AcousticMaterialRow
{
    SENCHA_FIELD("surface") SENCHA_LABEL("Surface")
    SENCHA_TOOLTIP("The surface of the material a brush wears, and every one under it. Empty is every surface not named above.")
    SENCHA_GAMEPLAY_TAG SENCHA_OPTIONAL
    std::string Surface{};

    SENCHA_FIELD("absorbs") SENCHA_LABEL("Absorbs")
    SENCHA_TOOLTIP("How much of the sound that meets it does not come back. Tiles 0.03, plaster 0.1, carpet 0.3, curtains 0.5.")
    SENCHA_RANGE(0, 1) SENCHA_OPTIONAL
    float Absorbs = AcousticMaterial{}.Absorbs;

    SENCHA_FIELD("absorbs_highs") SENCHA_LABEL("Absorbs highs")
    SENCHA_TOOLTIP("The same for the highs, never less than for the rest. More makes a room ring duller.")
    SENCHA_RANGE(0, 1) SENCHA_OPTIONAL
    float AbsorbsHighs = AcousticMaterial{}.AbsorbsHighs;

    SENCHA_FIELD("stops") SENCHA_LABEL("Stops")
    SENCHA_TOOLTIP("How much quieter a sound is behind it, however thin. 6 is half as loud, 20 a tenth.")
    SENCHA_UNITS("dB") SENCHA_MIN(0) SENCHA_OPTIONAL
    float DecibelsPerSolid = AcousticMaterial{}.DecibelsPerSolid;

    SENCHA_FIELD("stops_per_metre") SENCHA_LABEL("Stops per metre") SENCHA_TOOLTIP("And how much more for each metre of it.")
    SENCHA_UNITS("dB") SENCHA_MIN(0) SENCHA_OPTIONAL
    float DecibelsPerMetre = AcousticMaterial{}.DecibelsPerMetre;
};

// What sound does at each kind of surface. Docs: docs/audio/acoustic-materials.md.
struct SENCHA_DATA_TYPE("acoustic.materials", 1)
       SENCHA_LABEL("Acoustic materials")
       SENCHA_DESCRIPTION("What each kind of surface does to sound: how much it soaks up, and how much it stops.")
AcousticMaterialsDeclaration
{
    SENCHA_FIELD("surfaces") SENCHA_LABEL("Surfaces")
    SENCHA_TOOLTIP("The first that answers to a surface counts, so put Metal.Grate above Metal.")
    std::vector<AcousticMaterialRow> Surfaces;

    // Refuses a list with no rows, and a row that one above it always answers before.
    static std::string Finish(AcousticMaterialsDeclaration& declaration);
};

#if !defined(SENCHA_CODEGEN)
#  include <spatial/acoustic/AcousticMaterialsData.sencha.h>
#endif
