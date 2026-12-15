#include "workspace/SceneSettingsSource.h"

#include "authoring/CleanupGroupProperties.h"
#include "authoring/PresentationProperties.h"
#include "document/commands/ValueCommand.h"
#include "workspace/EditorWorkspace.h"

#include <render/GamePresentationLayer.h>

std::vector<PropertyNode> SceneSettingsSource::Nodes() const
{
    const PresentationSettingsLayer* game =
        Workspace.GamePresentation != nullptr ? Workspace.GamePresentation->Get() : nullptr;
    const PresentationLayerStack below = PresentationLayersAt(game, nullptr, {}, nullptr);
    const EditorDocument& document = Workspace.World.FocusDocument();
    return { PresentationProperties(document.GetPresentation(), below.Layers()), CleanupGroupProperties(document) };
}

PropertyEditResult SceneSettingsSource::CommitEdit(std::string_view key, std::string_view value)
{
    EditorDocument& document = Workspace.World.FocusDocument();
    if (IsCleanupGroupKey(key))
    {
        const std::optional<CleanupGroups> edited = EditCleanupGroups(document.GetCleanupGroups(), key, value);
        if (!edited.has_value())
            return PropertyEditResult::Refused;
        if (*edited == document.GetCleanupGroups())
            return PropertyEditResult::Unchanged;
        Workspace.Commands.Execute(MakeSetCleanupGroupsCommand(document.GetCleanupGroups(), *edited, document));
        return PropertyEditResult::Applied;
    }
    if (!IsPresentationKey(key))
        return PropertyEditResult::Gone;
    const std::optional<PresentationSettingsLayer> edited = EditPresentationLayer(document.GetPresentation(), key, value);
    if (!edited.has_value())
        return PropertyEditResult::Refused;
    if (*edited == document.GetPresentation())
        return PropertyEditResult::Unchanged;
    Workspace.Commands.Execute(MakeSetPresentationCommand(document.GetPresentation(), *edited, document));
    return PropertyEditResult::Applied;
}

PropertyEditResult SceneSettingsSource::Act(std::string_view key, std::string_view verb, std::string_view)
{
    if (!IsCleanupGroupKey(key))
        return PropertyEditResult::Gone;
    EditorDocument& document = Workspace.World.FocusDocument();
    const std::optional<CleanupGroups> edited = ActOnCleanupGroups(document, key, verb);
    if (!edited.has_value())
        return PropertyEditResult::Refused;
    Workspace.Commands.Execute(MakeSetCleanupGroupsCommand(document.GetCleanupGroups(), *edited, document));
    return PropertyEditResult::Applied;
}
