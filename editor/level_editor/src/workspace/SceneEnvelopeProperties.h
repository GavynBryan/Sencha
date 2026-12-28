#pragma once

#include "properties/PropertySource.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

class EditorDocument;
class EditorWorkspace;
struct SceneEnvelope;

// What the open scene extends and includes, and whether it is only there to be extended or included.
// Each edit is one undoable step.
class SceneEnvelopeProperties final : public CommitOnlyPropertySource
{
public:
    // Opens the scene at an asset path.
    using OpenFn = std::function<bool(const std::string& scene)>;

    SceneEnvelopeProperties(EditorWorkspace& workspace, OpenFn open)
        : Workspace(workspace)
        , Open(std::move(open))
    {
    }

    [[nodiscard]] std::vector<PropertyNode> Nodes() const override;
    PropertyEditResult CommitEdit(std::string_view key, std::string_view value) override;
    PropertyEditResult Act(std::string_view key, std::string_view verb, std::string_view choice) override;
    [[nodiscard]] std::vector<std::string> Candidates(std::string_view key) const override;
    [[nodiscard]] std::vector<EntityReferenceChoice> ReferenceChoices(std::string_view key) const override;

private:
    PropertyEditResult Apply(SceneEnvelope edited);
    // Applies a choice of `scene` when this one can still be built with it; otherwise says why not, and keeps it to show.
    PropertyEditResult ApplyChoice(SceneEnvelope edited, std::string_view scene);
    PropertyEditResult Include(std::size_t index, std::string_view scene);
    PropertyEditResult PutOnto(std::size_t index, std::string_view entity);
    PropertyEditResult ActOnOnto(std::size_t index, std::string_view entity, std::string_view verb);
    [[nodiscard]] PropertyEditResult OpenScene(const std::string& scene) const;

    EditorWorkspace& Workspace;
    OpenFn Open;
    // Why the last choice was refused, shown until the scene next changes.
    std::string Refusal;
    const EditorDocument* Refused = nullptr;
    std::uint64_t RefusedAt = 0;
};
