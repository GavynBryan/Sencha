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
        return ApplyCleanupGroups(document, Workspace.Commands,
                                  EditCleanupGroups(document.GetCleanupGroups(), key, value));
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
    return ApplyCleanupGroups(document, Workspace.Commands, ActOnCleanupGroups(document, key, verb));
}
