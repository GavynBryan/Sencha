#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <authored/VerbResult.h>
#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <render/decal_marks/DecalMarkDefinition.h>

#include <cstdint>
#include <optional>

class DataAssetCache;
class DecalMarks;
class MaterialCache;

// Leaves marks when content asks, on a machine that presents: docs/renderer/decals.md, "Marks from play".
class DecalMarkOperations
{
public:
    DecalMarkOperations(DecalMarks& marks, MaterialCache& materials, const DataAssetCache& definitions)
        : Marks(&marks)
        , Materials(&materials)
        , Definitions(&definitions)
    {
    }

    SENCHA_VERB("decal.place")
    SENCHA_LABEL("Leave a mark")
    SENCHA_PHRASE("Leave {mark} at {point}")
    SENCHA_CATEGORY("Decals")
    SENCHA_DESCRIPTION("Leaves a mark on a surface, such as a bullet hole.")
    SENCHA_COSMETIC
    VerbRefusal<DecalMarkAnswer> Place(
        SENCHA_ARG("mark") SENCHA_LABEL("Mark") SENCHA_DESCRIPTION("What is left.") SENCHA_DATA_ASSET(kDecalMarkType)
            AuthoredDataRef mark,
        SENCHA_ARG("point") SENCHA_LABEL("Point") SENCHA_DESCRIPTION("Where, in world space.") Vec3d point,
        SENCHA_ARG("normal") SENCHA_LABEL("Normal") SENCHA_DESCRIPTION("Which way the surface faces there.")
            SENCHA_WIDGET("direction") Vec3d normal,
        SENCHA_ARG("target") SENCHA_LABEL("Target")
            SENCHA_DESCRIPTION("What was struck: only it and what hangs from it take the mark. With none, what stands "
                               "still at the point does.")
            SENCHA_OMIT_UNREPLICATED std::optional<EntityId> target = std::nullopt,
        SENCHA_ARG("seed") SENCHA_LABEL("Seed")
            SENCHA_DESCRIPTION("Picks the picture, size and roll: the same seed leaves the same mark. 0 picks them by "
                               "the point.") std::int64_t seed = 0,
        SENCHA_ARG("scale") SENCHA_LABEL("Scale") SENCHA_DESCRIPTION("How large, of the size the mark authors.")
            SENCHA_MIN(0.01) float scale = 1.0f);

private:
    DecalMarks* Marks;
    MaterialCache* Materials;
    const DataAssetCache* Definitions;
};

#if !defined(SENCHA_CODEGEN)
#  include <render/decal_marks/DecalMarkVerbs.sencha.h>
#endif
