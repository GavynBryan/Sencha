#pragma once

#include "data/DataArrayEdit.h"
#include "data/DataDocumentSet.h"
#include "project/ProjectFiles.h"

#include <core/json/JsonValue.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct DataFieldSchema;

// What an edit to the open effect's emitters came to.
enum class EmitterEditResult : std::uint8_t
{
    Applied,
    // No effect is open, or the one open holds no data.
    NoEffect,
    // The effect's type has no schema to lay its emitters out.
    NoSchema,
    Full,
    // No emitter where the edit asked for one.
    OutOfRange,
};

// What a designer is told of an edit that did not apply.
[[nodiscard]] std::string EmitterEditRefusalText(EmitterEditResult result);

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
    // Another number whenever another emitter is selected, and the same one while its place or its key changes.
    [[nodiscard]] std::uint64_t Subject() const { return SubjectShown; }
    // Its path, empty when none is selected.
    [[nodiscard]] std::string SelectedEmitterPath() const;

    // `change` made to the open effect's data as one step; false, and nothing
    // changed, when it refuses or no effect is open.
    bool Edit(const std::function<bool(JsonValue& data)>& change);
    // As Edit, made to the emitters array as its schema `field` lays it out.
    EmitterEditResult EditEmitters(
        const std::function<DataArrayEditResult(JsonValue& emitters, const DataFieldSchema& field)>& change);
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
    std::uint64_t SubjectShown = 0;
};
