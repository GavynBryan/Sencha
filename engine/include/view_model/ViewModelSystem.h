#pragma once

#include <assets/data/DataAssetHandle.h>
#include <core/assets/AssetLease.h>
#include <ecs/EntityId.h>
#include <inventory/ItemDefinition.h>
#include <render/MaterialFade.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class ConsoleRegistry;
class DataAssetCache;
class EngineSchedule;
class MaterialCache;
class MaterialSetCache;
class SystemOrder;
class World;
struct FrameUpdateContext;
struct RuntimeAssets;
struct ViewModelDefinition;

// The player setting that picks a view model's placement by name. Empty, or a name
// the model lacks, picks its first.
inline constexpr std::string_view kViewModelPlacementCVar = "view_model.placement";

// What is held before the eye now. Entity is none while nothing is.
struct ShownViewModel
{
    // The model: a child of Camera, drawn with the world's other meshes.
    EntityId Entity;
    // The body it stands in for (presentation/BodyStandIn.h).
    EntityId Holder;
    EntityId Camera;
    ItemId Item;
    // The key of the mode it is dressed for; empty for an item without modes.
    std::string Mode;
    // How far it has gone from its last mode's materials to this one's, 0..1, for whatever else changes with them.
    float ModeShare = 1.0f;
};

// For a pass that draws the view model apart from the world, such as with its own
// field of view: the one entity to take, and whether there is one.
[[nodiscard]] ShownViewModel ViewModelShown(const World& world);

//=============================================================================
// ViewModelSystem
//
// When the active camera looks out from inside its subject, shows the view
// model of the first item that subject wears with one, as a child of the
// camera placed by the player's chosen placement, and makes it the subject's
// BodyStandIn. Takes it away when the item comes off, the camera changes or
// the holder sits, unless the model is shown seated. Draws it with a
// MaterialFade, dressed at once in its item's mode as it is raised and faded
// to another mode's materials in place, so the entity, its rig and whatever
// else is laid on it stay. Cosmetic and local: it is never saved or sent.
// Docs: docs/gameplay/view-models.md.
//=============================================================================
class ViewModelSystem
{
public:
    ViewModelSystem(const DataAssetCache& data, MaterialCache& materials, MaterialSetCache& sets,
                    const ConsoleRegistry* console);

    static void Order(SystemOrder& order);
    void FrameUpdate(FrameUpdateContext& ctx);
    // Lets go of its materials, whose caches go before the systems do.
    void Close();

private:
    struct Wanted
    {
        ShownViewModel Shown;
        DataAssetHandle Model;
        const ViewModelDefinition* Definition = nullptr;
    };

    [[nodiscard]] Wanted Want(const World& world) const;
    [[nodiscard]] bool StillShows(const World& world, const Wanted& wanted) const;
    void Show(World& world, const Wanted& wanted);
    void Hide(World& world);
    void Follow(World& world, const ViewModelDefinition& definition) const;
    void Dress(World& world, const Wanted& wanted, float seconds);

    const DataAssetCache* Data = nullptr;
    MaterialCache* Materials = nullptr;
    MaterialSetCache* Sets = nullptr;
    const ConsoleRegistry* Console = nullptr;
    DataAssetHandle Model;
    std::uint64_t ModelVersion = 0;
    std::optional<MaterialFade> Fade;
    // Every material it is drawn with in any mode, held while it is shown so a change of mode finds them resident.
    std::vector<AssetLease> Dressing;
};

// The placement setting, archived with the player's settings; once per registry.
void RegisterViewModelSettings(ConsoleRegistry& console);

// Registers the system and, given a console, the placement setting. A game whose
// camera never looks out from inside a body has no use for it.
ViewModelSystem& RegisterViewModel(EngineSchedule& schedule, RuntimeAssets& assets, ConsoleRegistry* console);
