#pragma once

#include "documents/DocumentRef.h"
#include "documents/DocumentSaveReport.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

enum class DocumentStep
{
    Undo,
    Redo,
};

// What an operation that would drop a document's changes does with them.
enum class DirtyDisposition
{
    Refuse,
    Save,
    Discard,
};

enum class ConflictChoice
{
    KeepMine,
    TakeFile,
};

// A project file moved, sidecar and all, as a file step moves one.
struct MovedFile
{
    std::string FromAsset;
    std::string ToAsset;
    std::filesystem::path From;
    std::filesystem::path To;
};

// What an open document did about its file changing on disk: took the new
// version (a clean document, or its own write), or held its own changes, which
// its next save reports as a conflict.
enum class ExternalChange
{
    NotOpen,
    Adopted,
    Held,
};

// One kind of open document, as the cross-document journal and save-all see it.
// Implementations notify their own observers and bring a stepped document forward.
class DocumentSource
{
public:
    virtual ~DocumentSource() = default;

    // Documents whose committed version differs from the file, or that hold an open edit.
    virtual void AppendChangedDocuments(std::vector<DocumentRef>& out) = 0;
    [[nodiscard]] virtual DocumentSaveResult SaveDocument(std::string_view key) = 0;
    [[nodiscard]] virtual bool SettleDocument(std::string_view key, ConflictChoice choice, std::string& error) = 0;
    virtual void StepDocument(std::string_view key, DocumentStep step) = 0;
    virtual void CancelDocumentEdits() = 0;
    // Throws the document's changes away and closes it.
    virtual void DiscardDocument(std::string_view key) = 0;

    // `file` changed on disk; a source whose documents do not live in files
    // that are watched never has one open.
    [[nodiscard]] virtual ExternalChange FileChangedOnDisk(const std::filesystem::path&)
    {
        return ExternalChange::NotOpen;
    }

    // What a person reading a prompt or a save report calls the document.
    [[nodiscard]] virtual std::string DocumentLabel(std::string_view key) const { return std::string(key); }
    // Whether an open document lives in `file`, or is kept beside it.
    [[nodiscard]] virtual bool HoldsFile(const std::filesystem::path&) const { return false; }
    // Closes the document open in `file` when no view shows it and it has nothing unsaved.
    virtual void LetGoOfUnshown(const std::filesystem::path&) {}
    // The file an open document lives in, or is kept beside, moved: the
    // document follows it, and its steps with it (DocumentSourceSet::Rekey).
    virtual void FileMoved(const MovedFile&) {}
    // Whether a document open in `file` writes the assets it names back as it
    // read them, rather than as the registry knows them now: then an asset it
    // names cannot move while it is open.
    [[nodiscard]] virtual bool KeepsNamesAsRead(const std::filesystem::path& file) const { return HoldsFile(file); }
    // A file step renamed, in `file`, an asset it names: it says the same, so a
    // document open in it takes the new bytes as what it last read.
    virtual void NamesRewritten(const std::filesystem::path&) {}
};
