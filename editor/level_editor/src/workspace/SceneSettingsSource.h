#pragma once

#include "properties/PropertySource.h"

#include <vector>

class EditorWorkspace;

// A scene's own presentation and cleanup groups, shown with nothing selected in
// a level that is not a world (a world's zones show theirs in the partition
// outline). Each edit is one undoable step.
class SceneSettingsSource final : public CommitOnlyPropertySource
{
public:
    explicit SceneSettingsSource(EditorWorkspace& workspace) : Workspace(workspace) {}

    [[nodiscard]] std::vector<PropertyNode> Nodes() const override;
    PropertyEditResult CommitEdit(std::string_view key, std::string_view value) override;
    PropertyEditResult Act(std::string_view key, std::string_view verb, std::string_view choice) override;

private:
    EditorWorkspace& Workspace;
};
