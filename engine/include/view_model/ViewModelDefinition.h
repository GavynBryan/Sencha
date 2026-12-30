#pragma once

#include <anim/AnimRigData.h>
#include <authored/AuthoredAnnotations.h>
#include <math/Vec.h>

#include <string>
#include <string_view>
#include <vector>

inline constexpr std::string_view kViewModelType = "view.model";

// One way to hold the model before the eye, in the camera's space: metres along its
// right, up and back, then turned and scaled about the model's origin.
struct SENCHA_RECORD ViewModelPlacement
{
    SENCHA_FIELD("name") SENCHA_LABEL("Name")
    SENCHA_TOOLTIP("What a player's setting picks it by, such as centered or right_hand.")
    std::string Name;

    SENCHA_FIELD("offset") SENCHA_LABEL("Offset") SENCHA_TOOLTIP("Along the camera's right, up and back.")
    SENCHA_UNITS("m") SENCHA_OPTIONAL
    Vec3d Offset = Vec3d::Zero();

    SENCHA_FIELD("rotation") SENCHA_LABEL("Rotation") SENCHA_TOOLTIP("Pitch, yaw and roll of the model.")
    SENCHA_UNITS("deg") SENCHA_OPTIONAL
    Vec3d Rotation = Vec3d::Zero();

    SENCHA_FIELD("scale") SENCHA_LABEL("Scale") SENCHA_MIN(0.001) SENCHA_OPTIONAL
    float Scale = 1.0f;

    friend bool operator==(const ViewModelPlacement&, const ViewModelPlacement&) = default;
};

// How the model looks while its item is in one of its modes (inventory/ItemDefinition.h, ItemMode).
struct SENCHA_RECORD ViewModelMode
{
    SENCHA_FIELD("mode") SENCHA_LABEL("Mode") SENCHA_TOOLTIP("The key of one of its item's modes.")
    std::string Mode;

    SENCHA_FIELD("materials") SENCHA_LABEL("Materials")
    SENCHA_TOOLTIP("One for each of the mesh's material slots, as the model's own are.") SENCHA_ASSET(Material)
    std::vector<std::string> Materials;

    friend bool operator==(const ViewModelMode&, const ViewModelMode&) = default;
};

// What a worn item looks like from behind the eye. Docs: docs/gameplay/view-models.md.
struct SENCHA_DATA_TYPE("view.model", 1)
       SENCHA_LABEL("View model")
       SENCHA_DESCRIPTION("What a worn item looks like to the one holding it, seen from inside their body.")
ViewModelDefinition
{
    SENCHA_FIELD("mesh") SENCHA_LABEL("Mesh") SENCHA_ASSET(SkinnedMesh)
    std::string Mesh;

    SENCHA_FIELD("materials") SENCHA_LABEL("Materials") SENCHA_TOOLTIP("One for each of the mesh's material slots.")
    SENCHA_ASSET(Material)
    std::vector<std::string> Materials;

    SENCHA_FIELD("rig") SENCHA_LABEL("Rig")
    SENCHA_TOOLTIP("How it animates, and its sockets, which answer first for the holder's.")
    SENCHA_DATA_ASSET(kAnimRigType) SENCHA_OPTIONAL
    std::string Rig{};

    SENCHA_FIELD("placements") SENCHA_LABEL("Placements")
    SENCHA_TOOLTIP("The first is used unless the view_model.placement setting names another.")
    std::vector<ViewModelPlacement> Placements;

    SENCHA_FIELD("shown_seated") SENCHA_LABEL("Shown seated")
    SENCHA_TOOLTIP("Still held while the holder sits, as a gunner's weapon is. Off for a driver's hands on a wheel.")
    SENCHA_OPTIONAL
    bool ShownSeated = false;

    SENCHA_FIELD("modes") SENCHA_LABEL("Modes")
    SENCHA_TOOLTIP("Its materials in a mode of its item. A mode not named here is drawn with the model's own.")
    SENCHA_OPTIONAL
    std::vector<ViewModelMode> Modes{};

    SENCHA_FIELD("mode_fade") SENCHA_LABEL("Mode fade")
    SENCHA_TOOLTIP("How long it takes to go from one mode's materials to another's. Raising it is never faded.")
    SENCHA_UNITS("s") SENCHA_MIN(0) SENCHA_OPTIONAL
    float ModeFade = 0.0f;

    // Refuses a model with no placement, two placements of one name, or a mode named twice or with another
    // number of materials than the model's own.
    static std::string Finish(ViewModelDefinition& definition);

    // The placement named `name`, else the first.
    [[nodiscard]] const ViewModelPlacement& PlacementNamed(std::string_view name) const;

    // The materials it is drawn with in the mode `mode`: that mode's, else its own.
    [[nodiscard]] const std::vector<std::string>& MaterialsIn(std::string_view mode) const;

    friend bool operator==(const ViewModelDefinition&, const ViewModelDefinition&) = default;
};

#if !defined(SENCHA_CODEGEN)
#  include <view_model/ViewModelDefinition.sencha.h>
#endif
