#include <view_model/ViewModelSystem.h>

#include <anim/AnimFactSubject.h>
#include <anim/AnimRig.h>
#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <assets/data/DataAssetCache.h>
#include <assets/runtime/RuntimeAssets.h>
#include <attach/LeasedMesh.h>
#include <camera/CameraExclusion.h>
#include <camera/CameraSubject.h>
#include <components/ActiveCameraService.h>
#include <core/assets/AssetRef.h>
#include <core/console/CVarRead.h>
#include <core/console/ConsoleRegistry.h>
#include <ecs/World.h>
#include <equipment/EquipmentComponents.h>
#include <inventory/Inventory.h>
#include <math/Quat.h>
#include <pawn/FirstPersonCameraSystem.h>
#include <presentation/BodyStandIn.h>
#include <render/skinned_mesh/SkinnedMeshComponent.h>
#include <seat/SeatRelations.h>
#include <view_model/ViewModelDefinition.h>
#include <world/transform/PresentationOffset.h>
#include <world/transform/TransformComponents.h>

#include <vector>

namespace
{
    // The body the active camera looks out from inside, if it does.
    EntityId LookingFromInside(const World& world, EntityId camera)
    {
        const CameraSubject* subject = world.TryGetIfRegistered<CameraSubject>(camera);
        const CameraExclusion* excluded = world.TryGetIfRegistered<CameraExclusion>(camera);
        return subject != nullptr && excluded != nullptr && excluded->Excluded == subject->Subject
                       && world.IsAlive(subject->Subject)
                   ? subject->Subject
                   : EntityId{};
    }

    void StandIn(World& world, EntityId holder, EntityId model)
    {
        if (BodyStandIn* standIn = world.TryGet<BodyStandIn>(holder))
            standIn->Entity = model;
        else
            world.AddComponent<BodyStandIn>(holder, BodyStandIn{ model });
    }

    std::vector<AssetRef> MaterialRefs(std::span<const std::string> paths)
    {
        std::vector<AssetRef> refs;
        for (const std::string& path : paths)
            refs.push_back(AssetRef{ .Type = AssetType::Material, .Path = path });
        return refs;
    }

    std::vector<MaterialHandle> HandlesOf(std::span<const AssetLease> leases)
    {
        std::vector<MaterialHandle> handles;
        for (const AssetLease& lease : leases)
            handles.push_back(MaterialHandle::FromToken(lease.OpaqueToken()));
        return handles;
    }

    // Its own materials and every mode's, or nothing while one is not resident.
    bool LeaseDressing(const World& world, const ViewModelDefinition& definition, std::vector<AssetLease>& out)
    {
        std::vector<std::string> every = definition.Materials;
        for (const ViewModelMode& mode : definition.Modes)
            every.insert(every.end(), mode.Materials.begin(), mode.Materials.end());
        return LeaseMaterials(world, MaterialRefs(every), out);
    }

    EntityId CreateModel(World& world, const ShownViewModel& at, SkinnedMeshHandle mesh, MaterialSetHandle materials,
                         DataAssetHandle rig)
    {
        const EntityId model = world.CreateEntity(world.GetEntityPartition(at.Camera));
        (void)ComponentStorageTraits<LocalTransform>::Add(world, model, LocalTransform{});
        world.AddComponent<Parent>(model, Parent{ at.Camera });
        world.AddComponent<InheritsPresentationOffset>(model, InheritsPresentationOffset{});
        world.AddComponent<SkinnedMeshComponent>(
            model, SkinnedMeshComponent{ .Mesh = mesh, .Materials = materials });
        if (rig.IsValid())
        {
            world.AddComponent<AnimFactSubject>(model, AnimFactSubject{ at.Holder });
            world.AddComponent<AnimRig>(model, AnimRig{ rig });
        }
        return model;
    }
}

ShownViewModel ViewModelShown(const World& world)
{
    const ShownViewModel* shown = world.TryGetResource<ShownViewModel>();
    return shown != nullptr && world.IsAlive(shown->Entity) ? *shown : ShownViewModel{};
}

ViewModelSystem::ViewModelSystem(const DataAssetCache& data, MaterialCache& materials, MaterialSetCache& sets,
                                 const ConsoleRegistry* console)
    : Data(&data)
    , Materials(&materials)
    , Sets(&sets)
    , Console(console)
{
}

// Placed against the camera as it is this frame.
void ViewModelSystem::Order(SystemOrder& order)
{
    order.AfterIfPresent<FirstPersonCameraSystem>();
}

void ViewModelSystem::FrameUpdate(FrameUpdateContext& ctx)
{
    World& world = ctx.Entities;
    const Wanted wanted = Want(world);
    if (!StillShows(world, wanted))
    {
        Hide(world);
        if (wanted.Definition != nullptr)
            Show(world, wanted);
    }
    if (wanted.Definition != nullptr && world.IsAlive(ViewModelShown(world).Entity))
    {
        Follow(world, *wanted.Definition);
        Dress(world, wanted, static_cast<float>(ctx.WallDeltaSeconds));
    }
}

// The first worn item with a view model, worn by the body the camera looks out from.
ViewModelSystem::Wanted ViewModelSystem::Want(const World& world) const
{
    const ActiveCameraService* active = world.TryGetResource<ActiveCameraService>();
    const ItemRegistry* items = world.TryGetResource<ItemRegistry>();
    const EntityId camera = active != nullptr ? active->GetActive() : EntityId{};
    const EntityId holder = world.IsAlive(camera) ? LookingFromInside(world, camera) : EntityId{};
    if (items == nullptr || !holder.IsValid())
        return {};
    for (const EquipmentRecord& record : EquipmentRecordsOf(world, holder))
    {
        const ItemDefinition* item = items->Get(record.Definition);
        if (item == nullptr || item->ViewModel.empty())
            continue;
        const DataAssetHandle model = Data->Find(item->ViewModel);
        const ViewModelDefinition* definition = Data->TryGet<ViewModelDefinition>(model, kViewModelType);
        if (definition == nullptr)
            continue;
        if (!definition->ShownSeated && SeatOf(world, holder).IsValid())
            return {};
        const ItemMode* mode = ItemModeOf(*item, record.Mode);
        return { .Shown = { .Entity = {},
                            .Holder = holder,
                            .Camera = camera,
                            .Item = record.Definition,
                            .Mode = mode != nullptr ? mode->Key : std::string{} },
                 .Model = model,
                 .Definition = definition };
    }
    return {};
}

bool ViewModelSystem::StillShows(const World& world, const Wanted& wanted) const
{
    const ShownViewModel shown = ViewModelShown(world);
    return shown.Entity.IsValid() && shown.Holder == wanted.Shown.Holder && shown.Camera == wanted.Shown.Camera
        && shown.Item == wanted.Shown.Item && Model == wanted.Model && ModelVersion == Data->GetReloadVersion(Model);
}

// Shows nothing until its mesh and every mode's materials are resident; raised already dressed for its mode.
void ViewModelSystem::Show(World& world, const Wanted& wanted)
{
    const ViewModelDefinition& definition = *wanted.Definition;
    LeasedMesh drawn;
    std::vector<AssetLease> dressed;
    if (LeaseMesh(world, AssetRef{ .Type = AssetType::SkinnedMesh, .Path = definition.Mesh }, {}, drawn)
            != LeasedMeshResult::Leased
        || !LeaseDressing(world, definition, Dressing)
        || !LeaseMaterials(world, MaterialRefs(definition.MaterialsIn(wanted.Shown.Mode)), dressed))
        return;
    Fade.emplace(*Materials, *Sets, HandlesOf(dressed));
    const DataAssetHandle rig = definition.Rig.empty() ? DataAssetHandle{} : Data->Find(definition.Rig);
    ShownViewModel shown = wanted.Shown;
    shown.Entity = CreateModel(world, shown, drawn.SkinnedHandle(), Fade->Set(), rig);
    StandIn(world, shown.Holder, shown.Entity);
    world.SetResource(shown);
    Model = wanted.Model;
    ModelVersion = Data->GetReloadVersion(Model);
}

void ViewModelSystem::Hide(World& world)
{
    const ShownViewModel* shown = world.TryGetResource<ShownViewModel>();
    if (shown == nullptr)
        return;
    const ShownViewModel was = *shown;
    world.SetResource(ShownViewModel{});
    Model = {};
    Dressing.clear();
    if (const BodyStandIn* standIn = world.IsAlive(was.Holder) ? world.TryGet<BodyStandIn>(was.Holder) : nullptr;
        standIn != nullptr && standIn->Entity == was.Entity)
        world.RemoveComponent<BodyStandIn>(was.Holder);
    if (world.IsAlive(was.Entity))
        world.DestroyEntity(was.Entity);
    Fade.reset();
}

void ViewModelSystem::Close()
{
    Fade.reset();
    Dressing.clear();
}

// In place: the entity keeps its set, and only what the set's materials are moves.
void ViewModelSystem::Dress(World& world, const Wanted& wanted, float seconds)
{
    std::vector<AssetLease> target;
    ShownViewModel& shown = world.GetResource<ShownViewModel>();
    if (wanted.Shown.Mode != shown.Mode
        && LeaseMaterials(world, MaterialRefs(wanted.Definition->MaterialsIn(wanted.Shown.Mode)), target))
    {
        Fade->To(HandlesOf(target), wanted.Definition->ModeFade);
        shown.Mode = wanted.Shown.Mode;
    }
    Fade->Advance(seconds);
    shown.ModeShare = Fade->Share();
}

// Kept in the camera's partition, and held as the player's setting says.
void ViewModelSystem::Follow(World& world, const ViewModelDefinition& definition) const
{
    const ShownViewModel shown = ViewModelShown(world);
    if (world.GetEntityPartition(shown.Entity) != world.GetEntityPartition(shown.Camera))
        world.MoveEntityToPartition(shown.Entity, world.GetEntityPartition(shown.Camera));
    const ViewModelPlacement& placement =
        definition.PlacementNamed(ReadCVarString(Console, kViewModelPlacementCVar, ""));
    world.TryGet<LocalTransform>(shown.Entity)->Value = { placement.Offset,
                                                          Quatf::FromPitchYawRollDegrees(placement.Rotation),
                                                          Vec3d::One() * placement.Scale };
}

void RegisterViewModelSettings(ConsoleRegistry& console)
{
    if (console.FindCVar(kViewModelPlacementCVar) != nullptr)
        return;
    console.RegisterCVar({
        .Name = std::string(kViewModelPlacementCVar),
        .Owner = "engine",
        .Type = CVarType::String,
        .DefaultValue = std::string{},
        .CurrentValue = std::string{},
        .Flags = CVarFlags::Archive,
        .Help = "How a view model is held, by the name of one of its placements. Empty holds it the first way.",
        .Source = { "player settings" },
    });
}

ViewModelSystem& RegisterViewModel(EngineSchedule& schedule, RuntimeAssets& assets, ConsoleRegistry* console)
{
    if (console != nullptr)
        RegisterViewModelSettings(*console);
    return schedule.Register<ViewModelSystem>(assets.DataAssets, assets.Materials, assets.MaterialSets, console);
}
