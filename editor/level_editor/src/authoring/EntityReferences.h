#pragma once

#include "document/EntityReference.h"
#include "properties/EntityReferenceProperty.h"

#include <core/identity/Id.h>
#include <ecs/EntityId.h>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class CommandStack;
class EditorDocument;
class SelectionService;
class World;
class WorldDocument;
struct PersistableRef;

struct EntityReferenceSubject
{
    const EditorDocument& Document;
    const World& Components;
    EntityId Entity;
};

// Which entities a reference field may name, supplied by the field.
struct EntityReferenceFilter
{
    // Null for every loaded document of the world, the world scene among them.
    const EditorDocument* Within = nullptr;
    // Empty admits every entity with a persistent identity.
    std::function<bool(const EntityReferenceSubject&)> Admits;
};

[[nodiscard]] std::vector<EntityReferenceChoice> EntityReferenceCandidates(WorldDocument& world,
                                                                           const EntityReferenceFilter& filter);
[[nodiscard]] std::optional<EntityReferenceSubject> AdmittedEntityReference(WorldDocument& world,
                                                                            const EntityReferenceFilter& filter,
                                                                            PersistentEntityId target);
// What a field in `holder` keeps of `named`. A handle means something else in another document, so it is kept only
// within its own.
[[nodiscard]] PersistableRef ReferenceKeptIn(const EditorDocument& holder, const EntityReferenceSubject& named,
                                             PersistentEntityId target);

void ShowEntityReference(PropertyNode& node, const EntityReferenceReading& reading);
// Every entity reference in the tree that does not yet say how it reads.
void ShowEntityReferences(std::vector<PropertyNode>& nodes, WorldDocument& world);

// A target in another loaded document is focused first, which clears the undo
// history as every focus change does. False when the target is not loaded.
bool SelectEntityReference(WorldDocument& world, SelectionService& selection, CommandStack& commands,
                           std::string_view value);
