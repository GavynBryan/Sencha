#pragma once

#include "data/DataDocumentSet.h"
#include "project/ProjectFiles.h"

#include <core/json/JsonValue.h>

#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct DataFieldSchema;

// The particle workspace's state, GUI-free (docs/editor/particle-workspace.md):
// the project's effects, the one open, its selected emitter, and the edits
// made to it, each a step of the document's journal or one live edit.
class ParticleEffectWorkbench
{
public:
    ParticleEffectWorkbench(DataDocumentStore& store, std::vector<std::filesystem::path> roots);

    DataDocumentSet Documents;

    void RefreshAssets();
    [[nodiscard]] const std::vector<ProjectFile>& Effects() const { return EffectFiles; }

    // The effect being authored: the last particle effect document made active.
    [[nodiscard]] DataDocument* Effect();
    [[nodiscard]] const DataDocument* Effect() const;
    [[nodiscard]] const JsonValue* EffectData() const;
    bool Open(std::string_view path, std::string& error);
    // Takes the active document as the effect being authored.
    void FollowActive();

    // The selected emitter, followed by its key through reordering and undo,
    // and by its place while it has no key.
    [[nodiscard]] std::optional<std::size_t> SelectedEmitter() const;
    void SelectEmitter(std::optional<std::size_t> index);
    // Its path, empty when none is selected.
    [[nodiscard]] std::string SelectedEmitterPath() const;

    // `change` made to the open effect's data as one step; false, and nothing
    // changed, when it refuses or no effect is open.
    bool Edit(const std::function<bool(JsonValue& data)>& change);
    // As Edit, made to the emitters array as its schema `field` lays it out.
    bool EditEmitters(const std::function<bool(JsonValue& emitters, const DataFieldSchema& field)>& change);
    // One live edit: each preview lands in the document's open edit, which a
    // commit makes one step and a cancel puts back.
    bool PreviewEdit(const std::function<bool(JsonValue& data)>& change);
    void CommitEdit();
    void CancelEdit();
    [[nodiscard]] bool IsEditing() const;

private:
    std::vector<std::filesystem::path> Roots;
    std::vector<ProjectFile> EffectFiles;
    std::string EffectPath;
    std::string SelectedKey;
    // Where the selected emitter stood when it was selected or keyed, for while it has no key.
    std::optional<std::size_t> UnkeyedPlace;
};
