#include "documents/DocumentSourceSet.h"

#include <algorithm>
#include <cassert>
#include <string>

void DocumentSourceSet::AddSource(DocumentSource& source)
{
    if (std::ranges::find(Sources, &source) == Sources.end())
        Sources.push_back(&source);
}

void DocumentSourceSet::RemoveSource(DocumentSource& source)
{
#ifndef NDEBUG
    std::vector<DocumentRef> changed;
    source.AppendChangedDocuments(changed);
    assert(changed.empty() && "a document source was destroyed with changes nobody saved or discarded");
#endif
    EraseSteps([&](const DocumentRef& step) { return step.Source == &source; });
    Report.RemoveSource(source);
    std::erase(Sources, &source);
    ReportObservers.Notify(nullptr);
}

void DocumentSourceSet::Record(DocumentRef document)
{
    assert(!Stepping && "a document recorded a new step while the journal was retaking one");
    Steps.resize(Cursor);
    if (Joining == 0)
        ++LastAct;
    Steps.push_back({ std::move(document), LastAct });
    ++Cursor;
}

DocumentSourceSet::JoinedSteps::JoinedSteps(DocumentSourceSet& journal)
    : Journal(journal)
{
    if (Journal.Joining++ == 0)
        ++Journal.LastAct;
}

DocumentSourceSet::JoinedSteps::~JoinedSteps()
{
    --Journal.Joining;
}

void DocumentSourceSet::ForgetDocument(const DocumentRef& document)
{
    EraseSteps([&](const DocumentRef& step) { return step == document; });
    Report.Remove(document);
    ReportObservers.Notify(nullptr);
}

void DocumentSourceSet::Rekey(const DocumentRef& document, std::string key)
{
    for (TakenStep& step : Steps)
        if (step.Document == document)
            step.Document.Key = key;
    Report.Remove(document);
    ReportObservers.Notify(nullptr);
}

void DocumentSourceSet::FileMoved(const MovedFile& moved)
{
    for (DocumentSource* source : Sources)
        source->FileMoved(moved);
}

void DocumentSourceSet::Undo()
{
    CancelEdits();
    const std::size_t act = CanUndo() ? Steps[Cursor - 1].Act : 0;
    while (CanUndo() && Steps[Cursor - 1].Act == act)
    {
        --Cursor;
        Step(DocumentStep::Undo);
    }
}

void DocumentSourceSet::Redo()
{
    CancelEdits();
    const std::size_t act = CanRedo() ? Steps[Cursor].Act : 0;
    while (CanRedo() && Steps[Cursor].Act == act)
    {
        Step(DocumentStep::Redo);
        ++Cursor;
    }
}

void DocumentSourceSet::CancelEdits()
{
    for (DocumentSource* source : Sources)
        source->CancelDocumentEdits();
}

void DocumentSourceSet::DiscardAll()
{
    for (const DocumentRef& document : ChangedDocuments())
        document.Source->DiscardDocument(document.Key);
}

const DocumentSaveReport& DocumentSourceSet::SaveAll()
{
    for (const DocumentRef& document : ChangedDocuments())
        (void)Save(document);
    return Report;
}

bool DocumentSourceSet::SaveChanged(std::string& error)
{
    const std::vector<DocumentRef> changed = ChangedDocuments();
    (void)SaveAll();
    for (const DocumentRef& document : changed)
    {
        const DocumentSaveResult* result = Report.Find(document);
        if (result == nullptr)
            continue;
        const std::string label = "'" + document.Source->DocumentLabel(document.Key) + "'";
        if (result->Status == DocumentSaveStatus::Conflict)
            error = label + " changed on disk; settle it before going on";
        else if (result->Status == DocumentSaveStatus::Failed)
            error = label + " could not be saved" + (result->Error.empty() ? "" : ": " + result->Error);
        else
            continue;
        return false;
    }
    return true;
}

DocumentSaveResult DocumentSourceSet::Save(const DocumentRef& document)
{
    DocumentSaveResult result = document.Source->SaveDocument(document.Key);
    result.Document = document;
    Report.Add(result);
    ReportObservers.Notify(&result);
    return result;
}

bool DocumentSourceSet::Settle(const DocumentRef& document, ConflictChoice choice, std::string& error)
{
    if (!document.Source->SettleDocument(document.Key, choice, error))
        return false;
    Report.Remove(document);
    ReportObservers.Notify(nullptr);
    return true;
}

std::vector<DocumentRef> DocumentSourceSet::ChangedDocuments() const
{
    std::vector<DocumentRef> changed;
    for (DocumentSource* source : Sources)
        source->AppendChangedDocuments(changed);
    return changed;
}

ExternalChange DocumentSourceSet::FileChangedOnDisk(const std::filesystem::path& file)
{
    for (DocumentSource* source : Sources)
        if (const ExternalChange change = source->FileChangedOnDisk(file); change != ExternalChange::NotOpen)
            return change;
    return ExternalChange::NotOpen;
}

bool DocumentSourceSet::HoldsFile(const std::filesystem::path& file) const
{
    return std::ranges::any_of(Sources, [&](const DocumentSource* source) { return source->HoldsFile(file); });
}

void DocumentSourceSet::LetGoOfUnshown(const std::filesystem::path& file)
{
    for (DocumentSource* source : Sources)
        source->LetGoOfUnshown(file);
}

bool DocumentSourceSet::KeepsNamesAsRead(const std::filesystem::path& file) const
{
    return std::ranges::any_of(Sources, [&](const DocumentSource* source) { return source->KeepsNamesAsRead(file); });
}

void DocumentSourceSet::NamesRewritten(const std::filesystem::path& file)
{
    for (DocumentSource* source : Sources)
        source->NamesRewritten(file);
}

void DocumentSourceSet::Step(DocumentStep step)
{
    // A copy: the observer may bring another workspace forward, and nothing it
    // runs may hold a reference into the journal.
    const DocumentRef document = Steps[Cursor].Document;
    if (StepObserver)
        StepObserver(document, step);
    Stepping = true;
    document.Source->StepDocument(document.Key, step);
    Stepping = false;
}

template <typename Predicate>
void DocumentSourceSet::EraseSteps(Predicate&& matches)
{
    const auto taken = static_cast<std::ptrdiff_t>(Cursor);
    const auto ofStep = [&](const TakenStep& step) { return matches(step.Document); };
    Cursor -= static_cast<std::size_t>(std::count_if(Steps.begin(), Steps.begin() + taken, ofStep));
    std::erase_if(Steps, ofStep);
}
