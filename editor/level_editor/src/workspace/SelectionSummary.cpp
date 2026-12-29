#include "workspace/SelectionSummary.h"

#include "authoring/ComponentPropertySource.h"
#include "document/EntityLabel.h"
#include "document/EntityNameComponent.h"
#include "document/EditorDocument.h"
#include "scene_source/SceneSourcePaths.h"
#include "vocabulary/UndeclaredTagRows.h"
#include "workspace/DecisionAgentChecklist.h"
#include "workspace/EditorWorkspace.h"
#include "workspace/ElementVerbs.h"
#include "workspace/EntityVerbs.h"
#include "workspace/FaceUvSource.h"
#include "workspace/LightingDiagnostics.h"
#include "workspace/PartitionOutline.h"
#include "workspace/SceneEnvelopeProperties.h"
#include "workspace/SceneSettingsSource.h"

#include <world/identity/PersistentIdComponent.h>

#include <algorithm>
#include <format>

namespace
{
std::string Counted(std::size_t count, std::string_view one, std::string_view many)
{
    return std::format("{} {}", count, count == 1 ? one : many);
}

// How one object is known besides its name: the prefab it is an instance of or inherited from,
// and the id its scene file and the console name it by.
std::string KnownAs(const EditorDocument& document, EntityId entity)
{
    std::string line;
    if (document.IsSceneInstanceMember(entity))
        if (const std::string source = document.SceneInstanceSourceOf(entity); !SceneSourceStem(source).empty())
            line = std::format("instance of {}", SceneSourceStem(source));
    if (document.IsInherited(entity))
        line = std::format("inherited from {}", SceneSourceStem(document.GetEnvelope().Extends));
    const World& world = document.GetScene().GetRegistry().Components;
    if (const auto* id = world.TryGet<PersistentIdComponent>(entity); id != nullptr && id->Id.IsValid())
        line += std::format("{}id {:016x}", line.empty() ? "" : " \xC2\xB7 ", id->Id.Value);
    return line;
}

void DescribeOneObject(WorkspaceSelectionFacet& facet, const EditorDocument& document, EntityId entity,
                       const SelectionSources& sources)
{
    facet.Title = EntityLabel(document, entity);
    facet.Subtitle = KnownAs(document, entity);
    if (document.GetScene().GetRegistry().Components.HasComponent<EntityNameComponent>(entity))
        facet.TitleProperty = { .Source = &sources.Components,
                                .Key = sources.Components.KeyOf(ResolveComponentTypeId<EntityNameComponent>(), "value") };
    if (sources.Decisions != nullptr && !sources.Decisions->Nodes().empty())
        facet.Sections.push_back({ .Heading = "What it needs", .Source = sources.Decisions });
    if (sources.UndeclaredTags != nullptr && !sources.UndeclaredTags->Nodes().empty())
        facet.Sections.push_back({ .Heading = std::string(UndeclaredTagRows::kHeading), .Source = sources.UndeclaredTags });
    if (!sources.Lighting.Nodes().empty())
        facet.Sections.push_back({ .Heading = "Lighting", .Source = &sources.Lighting });
}

WorkspaceSelectionFacet WholeScene(const EditorDocument& document, const SelectionSources& sources)
{
    WorkspaceSelectionFacet scene{ .Title = "Scene" };
    if (const std::string& base = document.GetEnvelope().Extends; !base.empty())
        scene.Subtitle = std::format("extends {}", SceneSourceStem(base));
    scene.Sections.push_back({ .Heading = {}, .Source = &sources.Envelope });
    scene.Sections.push_back({ .Heading = {}, .Source = &sources.Scene });
    return scene;
}

WorkspaceSelectionFacet PickedZone(const SelectionSources& sources)
{
    WorkspaceSelectionFacet zone{ .Title = sources.Partition.Title() };
    if (!zone.Title.empty())
        zone.Sections.push_back({ .Heading = {}, .Source = &sources.Partition });
    return zone;
}
} // namespace

WorkspaceSelectionFacet SelectionOf(EditorWorkspace& workspace, const SelectionSources& sources)
{
    const std::span<const SelectableRef> selected = workspace.Selection.GetSelection();
    if (selected.empty())
        return workspace.World.IsWorld() ? PickedZone(sources) : WholeScene(workspace.World.FocusDocument(), sources);

    WorkspaceSelectionFacet facet;
    facet.Revision = workspace.Selection.Revision();
    facet.Actions = sources.Verbs.Relevant();
    facet.Staged = workspace.HasStagedElementEdit();
    if (!sources.Verbs.Nodes().empty())
        facet.Sections.push_back({ .Heading = "Settings", .Source = &sources.Verbs });

    const auto countOf = [&](auto is) {
        return static_cast<std::size_t>(std::ranges::count_if(selected, is));
    };
    const MeshElementKind kind = workspace.MeshEdit.GetElementKind();
    std::size_t elements = 0;
    switch (kind)
    {
    case MeshElementKind::Face:
        elements = countOf([](const SelectableRef& ref) { return ref.IsFace(); });
        facet.Title = Counted(elements, "face", "faces");
        break;
    case MeshElementKind::Edge:
        elements = countOf([](const SelectableRef& ref) { return ref.IsEdge(); });
        facet.Title = Counted(elements, "edge", "edges");
        break;
    case MeshElementKind::Vertex:
        elements = countOf([](const SelectableRef& ref) { return ref.IsVertex(); });
        facet.Title = Counted(elements, "vertex", "vertices");
        break;
    case MeshElementKind::Object:
    default:
        break;
    }

    // Objects, or objects held while an element mode waits for elements to be
    // picked on them: named for the objects.
    if (elements == 0)
    {
        const std::size_t objects = countOf([](const SelectableRef& ref) { return ref.IsEntity(); });
        if (objects == 0)
            return {};
        const auto one = std::ranges::find_if(selected, [](const SelectableRef& ref) { return ref.IsEntity(); });
        facet.Title = Counted(objects, "object", "objects");
        if (objects == 1)
            DescribeOneObject(facet, workspace.World.FocusDocument(), one->Entity, sources);
        facet.Details.push_back({ .Heading = {}, .Source = &sources.Components });
        if (!facet.Staged)
            for (std::string& verb : sources.Entities.Relevant())
                facet.Actions.push_back(std::move(verb));
        return facet;
    }

    if (kind == MeshElementKind::Face)
    {
        if (!facet.Staged)
            for (std::string& verb : sources.Uv.Relevant())
                facet.Actions.push_back(std::move(verb));
        if (!sources.Uv.Nodes().empty())
            facet.Sections.push_back({ .Heading = "Texture", .Source = &sources.Uv });
    }
    return facet;
}
