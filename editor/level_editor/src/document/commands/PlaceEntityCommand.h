#pragma once

#include "commands/ICommand.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/EntitySnapshot.h"
#include "document/placement/PlacementRules.h"
#include "selection/SelectableRef.h"
#include "selection/SelectionService.h"

#include <math/geometry/3d/Transform3d.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <optional>
#include <string>
#include <utility>

// Makes one new entity as one step, selecting it: carrying one placeable
// component as it starts there (a light, a decal), a child of `parent` if there
// is one, and named after it; with
// no component key, empty and named Entity; or as a snapshot a recipe built,
// selected only when given a selection. The first execute builds it; a redo
// restores what that built, its identity included, and an undo finds it by
// that identity, whatever handle another step's undo restored it under.
class PlaceEntityCommand final : public ICommand
{
public:
    PlaceEntityCommand(std::string componentKey, Transform3f placement, EditorDocument& document,
                       SelectionService& selection, std::string heldAssetPath = {}, EntityId parent = {})
        : ComponentKey(std::move(componentKey))
        , HeldAssetPath(std::move(heldAssetPath))
        , Parent(parent)
        , Placement(placement)
        , Document(document)
        , Selection(&selection)
    {
    }

    PlaceEntityCommand(EntitySnapshot built, EditorDocument& document, SelectionService* selection)
        : Document(document)
        , Selection(selection)
        , Snapshot(std::move(built))
    {
    }

    void Execute() override
    {
        if (Selection != nullptr)
            PreviousSelection = Selection->GetSnapshot();
        const EntityId entity = Snapshot.has_value() ? Document.RestoreEntity(*Snapshot) : Build();
        if (!entity.IsValid())
            return;
        if (!Identity.IsValid())
        {
            Snapshot = Document.CaptureEntity(entity);
            Identity = Document.GetScene().PersistentIdOf(entity);
        }
        Document.MarkDirty();
        if (Selection != nullptr)
            Selection->SetSelection({ SelectableRef::EntitySelection(Document.GetRegistry().Id, entity) });
    }

    void Undo() override
    {
        if (const EntityId entity = Placed(); entity.IsValid())
            Document.GetScene().DestroyEntity(entity);
        if (Selection != nullptr)
            Selection->ApplySnapshot(PreviousSelection);
        Document.MarkDirty();
    }

    [[nodiscard]] EntityId Placed() const { return Document.GetScene().EntityWithPersistentId(Identity); }

private:
    [[nodiscard]] EntityId Build()
    {
        EditorScene& scene = Document.GetScene();
        if (ComponentKey.empty())
            return scene.CreateEntity(Placement, "Entity");
        IComponentSerializer* serializer = EditorSceneSerializers().FindByJsonKey(ComponentKey);
        if (serializer == nullptr || serializer->Placement().Label.empty())
            return {};
        World& world = scene.GetRegistry().Components;
        const ComponentId component = world.GetComponentIdByType(serializer->TypeId());
        const ComponentMeta* meta = component != InvalidComponentId ? world.GetMeta(component) : nullptr;
        if (meta == nullptr)
            return {};

        const EntityId entity = scene.CreateEntity(Placement, serializer->Placement().Label);
        (void)scene.SetParent(entity, Parent);
        scene.SetWorldTransform(entity, Placement);
        std::vector<std::byte> start = serializer->DefaultBytes();
        const PlacementRules& rules = PlacementRulesOf(ComponentKey);
        const AssetLease heldUntilAdded =
            rules.Initialize != nullptr ? rules.Initialize(Document, HeldAssetPath, Parent, Placement, start)
                                        : AssetLease{};
        world.AddComponentRaw(entity, component, start.size() == meta->Size ? start.data() : nullptr, meta->Size);
        return entity;
    }

    std::string ComponentKey;
    std::string HeldAssetPath;
    EntityId Parent; // read by the first execute only: the snapshot holds it by identity
    Transform3f Placement = Transform3f::Identity();
    EditorDocument& Document;
    SelectionService* Selection = nullptr;
    std::optional<EntitySnapshot> Snapshot;
    SelectionSnapshot PreviousSelection;
    PersistentEntityId Identity;
};
