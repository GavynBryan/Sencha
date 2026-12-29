#pragma once

#include <assets/data/DataAssetHandle.h>
#include <ecs/EntityId.h>
#include <inventory/ItemDefinition.h>

#include <cstdint>
#include <string_view>

class ConsoleRegistry;
class DataAssetCache;
class EngineSchedule;
class SystemOrder;
class World;
struct FrameUpdateContext;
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
// the holder sits, unless the model is shown seated. Cosmetic and local: it is
// never saved or sent. Docs: docs/gameplay/view-models.md.
//=============================================================================
class ViewModelSystem
{
public:
    ViewModelSystem(const DataAssetCache& data, const ConsoleRegistry* console);

    static void Order(SystemOrder& order);
    void FrameUpdate(FrameUpdateContext& ctx);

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

    const DataAssetCache* Data = nullptr;
    const ConsoleRegistry* Console = nullptr;
    DataAssetHandle Model;
    std::uint64_t ModelVersion = 0;
};

// The placement setting, archived with the player's settings; once per registry.
void RegisterViewModelSettings(ConsoleRegistry& console);

// Registers the system and, given a console, the placement setting. A game whose
// camera never looks out from inside a body has no use for it.
ViewModelSystem& RegisterViewModel(EngineSchedule& schedule, const DataAssetCache& data, ConsoleRegistry* console);
