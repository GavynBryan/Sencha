#pragma once

#include "documents/DocumentSource.h"
#include "project/ProjectFiles.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class DocumentSourceSet;

// `text` -- a content document, JSON or JSON5 -- naming the asset that moved
// from `from` to `to` where it names it: a bare path becomes {id, path} at the
// new path, the path of an {id, path} reference becomes the new path, and a
// part of the file (`#anim:Walk`) or a moved scene's cooked form (.smap) moves
// with it. Comments and everything else stay exactly as written; nullopt when
// `text` names the asset nowhere.
[[nodiscard]] std::optional<std::string> NamingMovedAsset(std::string_view text, std::string_view from,
                                                          std::string_view to, AssetId id);

// The first free "<name> copy", "<name> copy 2"... beside the file at `from`,
// inserted before the first dot of its name, so "move.profile.sdata" copies to
// "move copy.profile.sdata".
[[nodiscard]] std::string CopyPath(std::string_view from, const std::function<bool(const std::string&)>& taken);

// Where `written` -- a place in the project without its scheme or extension,
// as a rename asks for it -- puts the file at `from`; empty for nowhere.
[[nodiscard]] std::string RenamedPath(std::string_view from, std::string_view written);

// Whether the path is of a file a step put away.
[[nodiscard]] bool IsTrashedAsset(std::string_view assetPath);

// What a file step did to the project's files, for whoever keeps a view of them
// (the registry, the cook's cache, open documents, the shelf).
struct ProjectFileChange
{
    enum class Kind : std::uint8_t
    {
        Gone,
        Appeared,
        // It says something else now.
        Rewritten,
    };

    Kind What = Kind::Gone;
    std::string AssetPath;
    std::filesystem::path File;
    // The content root holding it.
    std::filesystem::path Root;
};

// What file steps ask of whoever owns the project's files. Whether an editor
// holds a file, and writes back the names it read, the journal answers: a held
// file follows a move but is not trashed, and a file named by one that keeps
// names is not moved, since it would be saved naming where it was.
struct ProjectFileHooks
{
    // Whether the file is an asset (IsAssetFile), and so goes by an id.
    std::function<bool(const ProjectFile&)> IsAsset = {};
    std::function<void(const ProjectFileChange&)> Changed = {};
};

// A content document not yet in the project: where it goes, the id it is to state (FreeIdAt) and what else it says.
struct NewAssetFile
{
    std::string AssetPath;
    AssetId Id;
    std::string Text;
};

//=============================================================================
// ProjectFileSteps
// Making, moving, renaming, duplicating and trashing content files, each one
// journal step; the file keeps its sidecar and id, and the documents naming it follow
// (docs/assets/pipeline.md).
//=============================================================================
class ProjectFileSteps final : public DocumentSource
{
public:
    ProjectFileSteps(std::vector<std::filesystem::path> roots, DocumentSourceSet& journal, ProjectFileHooks hooks);
    ~ProjectFileSteps() override;

    ProjectFileSteps(const ProjectFileSteps&) = delete;
    ProjectFileSteps& operator=(const ProjectFileSteps&) = delete;

    [[nodiscard]] std::span<const std::filesystem::path> ContentRoots() const { return Roots; }
    // Counts every step taken, undone or redone, for views of the files to
    // know when they are out of date.
    [[nodiscard]] std::uint64_t Version() const { return Taken; }

    // Each returns why it did nothing; empty when it was done.
    [[nodiscard]] std::string Move(std::string_view assetPath, std::string_view toAssetPath);
    [[nodiscard]] std::string Duplicate(std::string_view assetPath, std::string_view toAssetPath);
    [[nodiscard]] std::string Trash(std::string_view assetPath);
    // A file from outside the project copied in as a new asset, its sidecar
    // (import settings) with it, into the first content root.
    [[nodiscard]] std::string Import(const std::filesystem::path& external, std::string_view toAssetPath);

    // The id a new asset at `assetPath` is born with: its path's, unless a file that has moved since took it along.
    // Reads the whole project.
    [[nodiscard]] AssetId FreeIdAt(std::string_view assetPath) const;
    // New assets with the texts given, as one step called `label`: all of them are made, or none. Undone, they go to
    // the trash as RecordMade's do.
    [[nodiscard]] std::string Make(std::string label, std::span<const NewAssetFile> made);

    // `text` in place of what the file holds. One an editor has open is refused: its document is what to edit.
    [[nodiscard]] std::string Rewrite(std::string label, std::string_view assetPath, std::string text);

    // A file just written, on its first save, as a step: undone, it goes to the trash as it then is, and a document open
    // on it follows it there and back.
    [[nodiscard]] std::string RecordMade(std::string_view assetPath);

    // DocumentSource: a file step has no unsaved state of its own.
    void AppendChangedDocuments(std::vector<DocumentRef>&) override {}
    [[nodiscard]] DocumentSaveResult SaveDocument(std::string_view) override { return {}; }
    [[nodiscard]] bool SettleDocument(std::string_view, ConflictChoice, std::string&) override { return true; }
    void StepDocument(std::string_view key, DocumentStep step) override;
    void CancelDocumentEdits() override {}
    void DiscardDocument(std::string_view) override {}
    [[nodiscard]] std::string DocumentLabel(std::string_view key) const override;

private:
    // One file rewritten by a step: what it held before and after.
    struct FileText
    {
        std::filesystem::path File;
        std::optional<std::string> Before;
        std::optional<std::string> After;
    };
    // One file renamed by a step.
    struct Rename
    {
        std::filesystem::path From;
        std::filesystem::path To;
    };
    struct Step
    {
        std::string Label;
        // Taken in order to do the step, and in reverse with sides swapped to undo it.
        std::vector<FileText> Before;
        std::vector<Rename> Renames;
        std::vector<FileText> After;
        std::vector<ProjectFileChange> Changes;
        // What open documents follow, once the files are renamed.
        std::vector<MovedFile> Moved;
    };

    enum class OpenFiles : std::uint8_t
    {
        Follow,
        Refuse,
    };
    [[nodiscard]] std::string Refusal(std::string_view assetPath, OpenFiles open,
                                      std::optional<ProjectFile>& file) const;
    // One folder a step, so two files of one name in it never meet.
    [[nodiscard]] std::filesystem::path TrashFolder() const;
    [[nodiscard]] std::filesystem::path RootOf(const std::filesystem::path& file) const;
    // Adds to `step` a copy of the file at `from`, as a new asset with its sidecar if it has one; why it cannot, or
    // empty.
    [[nodiscard]] std::string ArriveAsNew(Step& step, const std::filesystem::path& from,
                                          const std::filesystem::path& target, std::string_view toAssetPath,
                                          bool asset) const;
    // Takes a step that makes files, or takes away again those that could be written and says so.
    [[nodiscard]] std::string TakeOrPutBack(const Step& step);
    // The step of files that are there already: undone, each goes to the trash as it then is.
    [[nodiscard]] Step MadeStep(std::string label, std::vector<ProjectFileChange> made) const;
    // False when a file could not be written.
    bool Take(const Step& step, DocumentStep direction);
    // Whoever keeps a view of the files that this step was done or undone.
    void Tell(const Step& step, DocumentStep direction);
    void Record(Step step);

    std::vector<std::filesystem::path> Roots;
    DocumentSourceSet& Journal;
    ProjectFileHooks Hooks;
    std::vector<Step> Steps;
    std::uint64_t Taken = 0;
};
