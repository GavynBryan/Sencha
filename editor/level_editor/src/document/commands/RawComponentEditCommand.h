#pragma once

#include "commands/ICommand.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/EntityByIdentity.h"

#include <core/metadata/RuntimeSchema.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <cassert>
#include <cstddef>
#include <cstring>
#include <utility>
#include <vector>

// Edits a single component by its raw bytes, without naming its C++ type. The
// inspector uses this to make ANY component undoable — engine or game-module —
// driven only by the serializer registry. Components are trivially copyable
// (World guarantees memcpy-relocatable storage), so before/after byte snapshots
// are a complete record. Only the values the edit changed are written back: an
// asset handle among the others may since name nothing (AssetFieldEditCommand).
class RawComponentEditCommand : public ICommand
{
public:
    RawComponentEditCommand(EntityId entity,
                            ComponentId componentId,
                            std::vector<std::byte> before,
                            std::vector<std::byte> after,
                            EditorScene& scene,
                            EditorDocument& document)
        : Edited(scene, entity)
        , Component(componentId)
        , Before(std::move(before))
        , After(std::move(after))
        , Scene(scene)
        , Document(document)
    {
    }

    void Execute() override { Apply(Before, After); }
    void Undo() override    { Apply(After, Before); }

private:
    void Apply(const std::vector<std::byte>& from, const std::vector<std::byte>& to)
    {
        World& world = Scene.GetRegistry().Components;
        // The snapshot must be the whole component. A shorter one would leave
        // the tail as it stands rather than as it was recorded; a longer one
        // would write past the column. Both mean the snapshot was taken against
        // a different type than the one being written.
        const ComponentMeta* meta = world.GetMeta(Component);
        assert(meta != nullptr && meta->Size == from.size() && meta->Size == to.size()
               && "RawComponentEditCommand: snapshot is not this component's size");
        if (meta == nullptr || meta->Size != from.size() || meta->Size != to.size())
            return;
        const EntityId entity = Edited.Live();
        const auto* live = static_cast<const std::byte*>(std::as_const(world).GetComponentRaw(entity, Component));
        if (live == nullptr)
            return;
        std::vector<std::byte> bytes(live, live + meta->Size);
        for (std::size_t i = 0; i < bytes.size(); ++i)
            if (from[i] != to[i])
                bytes[i] = to[i];
        // A number is written whole, whichever of its bytes the edit changed.
        if (const IComponentSerializer* serializer = EditorSceneSerializers().FindByType(meta->TypeId))
            for (const RuntimeField& field : serializer->RuntimeFields())
                for (std::size_t at = field.Offset; at < field.Offset + field.Size * field.Count; at += field.Size)
                    if (std::memcmp(from.data() + at, to.data() + at, field.Size) != 0)
                        std::memcpy(bytes.data() + at, to.data() + at, field.Size);

        if (world.ReplaceComponentRaw(entity, Component, bytes.data()))
            Document.MarkDirty();
    }

    EntityByIdentity       Edited;
    ComponentId            Component;
    std::vector<std::byte> Before;
    std::vector<std::byte> After;
    EditorScene&            Scene;
    EditorDocument&         Document;
};
