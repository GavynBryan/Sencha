#pragma once

#include "commands/ICommand.h"
#include "document/EditorDocument.h"
#include "document/EntityByIdentity.h"

#include <core/json/JsonValue.h>
#include <world/serialization/IComponentSerializer.h>

#include <cstddef>
#include <utility>
#include <vector>

// Adds a registered component to an entity by its ComponentId, undoably. The
// initial bytes come from the serializer's DefaultBytes() (value-initialized,
// honoring C++ default member initializers), so a new component starts at its
// intended defaults — not all-zero. Lets the inspector offer any registered
// component — engine or game-module — by identity.
//
// Adding one component can put several on the entity: a component declares what
// it cannot work without and the World provisions that set. So the undo is a
// diff rather than a single removal — what the add actually brought, which is
// not something this command could re-derive without a second copy of the rule.
class RawComponentAddCommand : public ICommand
{
public:
    RawComponentAddCommand(EntityId entity, ComponentId componentId,
                           std::vector<std::byte> initialBytes,
                           EditorScene& scene, EditorDocument& document)
        : Edited(scene, entity)
        , Component(componentId)
        , InitialBytes(std::move(initialBytes))
        , Scene(scene)
        , Document(document)
    {
    }

    // Starts at `values`, as a scene file states them, which may name assets.
    RawComponentAddCommand(EntityId entity, ComponentId componentId, IComponentSerializer& serializer, JsonValue values,
                           EditorScene& scene, EditorDocument& document)
        : Edited(scene, entity)
        , Component(componentId)
        , Serializer(&serializer)
        , Values(std::move(values))
        , Scene(scene)
        , Document(document)
    {
    }

    void Execute() override
    {
        World& world = Scene.GetRegistry().Components;
        const EntityId entity = Edited.Live();
        const ComponentMeta* meta = world.GetMeta(Component);
        if (meta == nullptr || !world.IsAlive(entity) || world.HasComponent(entity, Component))
            return;

        // Recomputed on every Execute, so a redo takes back exactly what that
        // redo brought rather than what the first add did.
        world.ComponentIdsOn(entity, Before);

        // Fires the component's OnAdd, which is what makes this balance the
        // OnRemove in Undo. Default bytes name no asset, so a retain/release
        // component retains nothing here; the reference it ends up owning
        // arrives later, through an edit to the field itself.
        const void* blob = (meta->Size > 0 && InitialBytes.size() == meta->Size)
            ? InitialBytes.data()
            : nullptr;
        if (Serializer != nullptr)
            (void)Document.RestoreComponent(entity, *Serializer, Values);
        else
            world.AddComponentRaw(entity, Component, blob, meta->Size);

        world.ComponentIdsOn(entity, After);
        Provisioned.clear();
        for (const ComponentId id : After)
            if (id != Component && !Carried(Before, id))
                Provisioned.push_back(id);

        Document.MarkDirty();
    }

    void Undo() override
    {
        World& world = Scene.GetRegistry().Components;
        // Reverse order, and the named component last: a provisioned component
        // may hold something its own OnRemove has to release, and none of them
        // should outlive the component that asked for it.
        for (std::size_t i = Provisioned.size(); i-- > 0;)
            Remove(world, Provisioned[i]);
        Provisioned.clear();
        Remove(world, Component);
        Document.MarkDirty();
    }

private:
    static bool Carried(const std::vector<ComponentId>& ids, ComponentId id)
    {
        for (const ComponentId carried : ids)
            if (carried == id)
                return true;
        return false;
    }

    // Through the component's own OnRemove hook. Undo now takes back
    // components this command did not name, and one of them may hold an asset
    // reference; a raw removal that skipped the hook would strand it.
    void Remove(World& world, ComponentId id)
    {
        if (const EntityId entity = Edited.Live(); world.HasComponent(entity, id))
            world.RemoveComponentRaw(entity, id);
    }

    EntityByIdentity         Edited;
    ComponentId              Component;
    std::vector<std::byte>   InitialBytes;
    IComponentSerializer*    Serializer = nullptr;
    JsonValue                Values;
    std::vector<ComponentId> Provisioned;
    std::vector<ComponentId> Before;
    std::vector<ComponentId> After;
    EditorScene&             Scene;
    EditorDocument&          Document;
};
