#pragma once

#include "documents/DocumentRef.h"
#include "documents/DocumentSaveReport.h"
#include "documents/DocumentSource.h"
#include "observers/WeakObserverList.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// One undo journal and one save-all across every kind of open document. A source
// registers itself and removes itself before it is destroyed.
class DocumentSourceSet
{
public:
    DocumentSourceSet() = default;
    DocumentSourceSet(const DocumentSourceSet&) = delete;
    DocumentSourceSet& operator=(const DocumentSourceSet&) = delete;
    DocumentSourceSet(DocumentSourceSet&&) = delete;
    DocumentSourceSet& operator=(DocumentSourceSet&&) = delete;

    void AddSource(DocumentSource& source);
    // A source leaves with no changes: whoever drops them decides to, through
    // a save or a discard, before the source is destroyed.
    void RemoveSource(DocumentSource& source);

    // Told which document a step is about to be retaken on, before it is, so
    // whatever shows that document can bring it forward.
    using StepObserverFn = std::function<void(const DocumentRef&, DocumentStep)>;
    void SetStepObserver(StepObserverFn observer) { StepObserver = std::move(observer); }

    // A document took a new step on its own history.
    void Record(DocumentRef document);
    // The steps recorded while one of these lives are undone and redone together.
    class JoinedSteps
    {
    public:
        explicit JoinedSteps(DocumentSourceSet& journal);
        ~JoinedSteps();
        JoinedSteps(const JoinedSteps&) = delete;
        JoinedSteps& operator=(const JoinedSteps&) = delete;
        JoinedSteps(JoinedSteps&&) = delete;
        JoinedSteps& operator=(JoinedSteps&&) = delete;

    private:
        DocumentSourceSet& Journal;
    };
    // The document's history is gone: it closed, reloaded or took the file's version.
    void ForgetDocument(const DocumentRef& document);
    // The document goes by `key` now: the steps taken in it are its still.
    void Rekey(const DocumentRef& document, std::string key);
    // Every source follows a file that moved.
    void FileMoved(const MovedFile& moved);

    // Open edits are cancelled before the newest step is retaken.
    void Undo();
    void Redo();
    [[nodiscard]] bool CanUndo() const { return Cursor > 0; }
    [[nodiscard]] bool CanRedo() const { return Cursor < Steps.size(); }
    void CancelEdits();
    // Every changed document's changes thrown away, and the documents closed.
    void DiscardAll();

    const DocumentSaveReport& SaveAll();
    // Saves every changed document; false, naming the first, when one conflicted
    // with its file or could not be written. Writing with problems still counts.
    [[nodiscard]] bool SaveChanged(std::string& error);
    DocumentSaveResult Save(const DocumentRef& document);
    bool Settle(const DocumentRef& document, ConflictChoice choice, std::string& error);
    [[nodiscard]] const DocumentSaveReport& LastSave() const { return Report; }
    // Told whenever LastSave changes: with the result when a save changed it,
    // with null when a settle or a document leaving did.
    using ReportObserver = WeakObserverList<const DocumentSaveResult*>;
    [[nodiscard]] std::shared_ptr<ReportObserver::Fn> SubscribeReport(ReportObserver::Fn fn)
    {
        return ReportObservers.Subscribe(std::move(fn));
    }
    [[nodiscard]] std::vector<DocumentRef> ChangedDocuments() const;
    // Offered to every source until one has the file open.
    [[nodiscard]] ExternalChange FileChangedOnDisk(const std::filesystem::path& file);
    [[nodiscard]] bool HoldsFile(const std::filesystem::path& file) const;
    void LetGoOfUnshown(const std::filesystem::path& file);
    [[nodiscard]] bool KeepsNamesAsRead(const std::filesystem::path& file) const;
    void NamesRewritten(const std::filesystem::path& file);

private:
    struct TakenStep
    {
        DocumentRef Document;
        // The same for every step taken as one.
        std::size_t Act = 0;
    };

    void Step(DocumentStep step);
    template <typename Predicate>
    void EraseSteps(Predicate&& matches);

    std::vector<DocumentSource*> Sources;
    std::vector<TakenStep> Steps;
    std::size_t LastAct = 0;
    int Joining = 0;
    // Steps before the cursor are taken; those after it are redoable.
    std::size_t Cursor = 0;
    bool Stepping = false;
    DocumentSaveReport Report;
    ReportObserver ReportObservers;
    StepObserverFn StepObserver;
};
