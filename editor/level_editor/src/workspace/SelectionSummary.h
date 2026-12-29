#pragma once

#include "workspaces/facets/SelectionFacet.h"

class EditorWorkspace;
class ElementVerbs;
class EntityVerbs;
class ComponentPropertySource;
class DecisionAgentChecklist;
class FaceUvSource;
class LightingDiagnostics;
class PartitionOutline;
class SceneEnvelopeProperties;
class SceneSettingsSource;
class UndeclaredTagRows;

// What the Level says about its selection, each part from whoever owns it.
struct SelectionSources
{
    ElementVerbs& Verbs;
    const EntityVerbs& Entities;
    FaceUvSource& Uv;
    ComponentPropertySource& Components;
    PartitionOutline& Partition;
    SceneEnvelopeProperties& Envelope;
    SceneSettingsSource& Scene;
    LightingDiagnostics& Lighting;
    // Null without assets, and so without decision profiles.
    DecisionAgentChecklist* Decisions = nullptr;
    // Null without a project to declare them in.
    UndeclaredTagRows* UndeclaredTags = nullptr;
};

// The Level's selection as the shell presents it: named for what it is, with
// the verbs for the element kind in hand and the settings they read, and a
// single object's components as its details, what its decision profile lacks and
// its part in the lighting beside them, its name the title it is renamed by. With no entity selected, what the
// zones outline picked is the selection, and in a level that is not a world,
// the scene, what it is built from and its settings.
[[nodiscard]] WorkspaceSelectionFacet SelectionOf(EditorWorkspace& workspace, const SelectionSources& sources);
