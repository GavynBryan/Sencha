#include "authoring/AnatomyEditing.h"

#include "authoring/AnatomyRefusal.h"
#include "authoring/AnatomySubject.h"
#include "authoring/AnatomyWriting.h"
#include "authoring/AnimationPreviewWorkspace.h"
#include "authoring/AnimationRigDocumentEdits.h"
#include "data/DataDocument.h"
#include "json/JsonObjectEdit.h"
#include "project/ProjectFileSteps.h"

#include <core/assets/AssetPath.h>

#include <format>
#include <utility>

namespace
{
// A name nothing has yet, so an anatomy an undo put away is never written over.
std::string UnusedAssetBeside(const DataDocumentStore& documents, std::string_view rigPath)
{
    std::string path = AssetBesideRig(rigPath, kAnatomyType);
    for (int number = 2; documents.IsRegistered(path); ++number)
        path = AssetBesideRig(rigPath, std::format("{}_{}", kAnatomyType, number));
    return path;
}
} // namespace

AnatomyEditing::AnatomyEditing(AnimationPreviewWorkspace& workspace, AnatomySubject& subject, ProjectFileSteps* files)
    : Workspace(workspace)
    , Subject(subject)
    , Files(files)
{
}

bool AnatomyEditing::Begin()
{
    if (!Open())
        return false;
    Workspace.Audition.Session.Pause();
    Workspace.Rig.Simulation.Pause();
    return true;
}

bool AnatomyEditing::Open()
{
    DataDocument* document = Subject.Document();
    if (document == nullptr || document->IsEditing())
        return false;
    Error_.clear();
    Before_ = Subject.Reading().Body;
    document->BeginEdit();
    Edited = document->VirtualPath();
    return true;
}

DataDocument* AnatomyEditing::EditedDocument() const
{
    DataDocument* document = Edited.empty() ? nullptr : Workspace.Documents.Find(Edited);
    return document != nullptr && document->IsEditing() ? document : nullptr;
}

bool AnatomyEditing::IsOpen() const
{
    const DataDocument* document = EditedDocument();
    return document != nullptr && document == Subject.Document();
}

AnatomyWriting AnatomyEditing::WritingFromBefore()
{
    DataDocument& document = *Subject.Document();
    document.PreviewRoot(document.CommittedRoot());
    Workspace.Documents.Store().Validate(document);
    return { document, *Workspace.Documents.Store().SchemaOf(document) };
}

bool AnatomyEditing::Put(JsonValue root)
{
    DataDocument& document = *Subject.Document();
    Workspace.Documents.ApplyEdit(document, std::move(root), DataEdit::Preview);
    Error_ = WhyRefused(Before_, ReadAnatomy(document.ComposedData()));
    if (!Error_.empty())
        Workspace.Documents.ApplyEdit(document, document.CommittedRoot(), DataEdit::Preview);
    return Error_.empty();
}

bool AnatomyEditing::Put(const AnatomyData& after)
{
    AnatomyWriting writing = WritingFromBefore();
    writing.Change(Before_, after);
    return Put(std::move(writing).TakeRoot());
}

void AnatomyEditing::Preview(const AnatomyData& after)
{
    if (IsOpen())
        (void)Put(after);
}

bool AnatomyEditing::Commit(const AnatomyData& after)
{
    if (!IsOpen() || !Put(after))
    {
        Cancel();
        return false;
    }
    KeepWhatIsPut();
    return true;
}

void AnatomyEditing::Cancel()
{
    if (DataDocument* document = EditedDocument())
        Workspace.Documents.Store().CancelEdit(*document);
    Edited.clear();
}

bool AnatomyEditing::Step(const AnatomyData& after)
{
    Error_.clear();
    Subject.Refresh();
    return Subject.Document() == nullptr ? Make(after) : Open() && Commit(after);
}

bool AnatomyEditing::Write(const std::function<bool(AnatomyWriting&)>& change)
{
    if (!Open())
        return false;
    AnatomyWriting writing = WritingFromBefore();
    if (!change(writing) || !Put(std::move(writing).TakeRoot()))
    {
        Cancel();
        return false;
    }
    KeepWhatIsPut();
    return true;
}

void AnatomyEditing::KeepWhatIsPut()
{
    Workspace.Documents.Store().CommitEdit(*Subject.Document());
    Edited.clear();
}

bool AnatomyEditing::Make(const AnatomyData& body)
{
    const std::string& rig = Workspace.Rig.Path;
    if (rig.empty() || !Subject.Missing().empty() || body.Parts.empty())
        return false;
    AnatomyData made = body;
    made.SkeletonPath = Workspace.Rig.Data()->SkeletonPath;
    const JsonValue data = NewAnatomyDocument(made);
    Error_ = WhyRefused({}, ReadAnatomy(data));
    if (!Error_.empty())
        return false;
    const std::string path = UnusedAssetBeside(Workspace.Documents.Store(), rig);

    const DocumentSourceSet::JoinedSteps joined(Workspace.Sources);
    const std::size_t active = Workspace.Documents.ActiveIndex();
    if (Workspace.Documents.Create(kAnatomyType, ContentRelativePath(path), Error_, &data) == nullptr)
        return false;
    if (Files != nullptr)
        Error_ = Files->RecordMade(path);
    if (Error_.empty())
        (void)EditAnimationRig(Workspace.Documents, rig, [&](JsonValue& root) {
            JsonValue* named = root.Find("data");
            if (named == nullptr)
                return false;
            SetMember(*named, "anatomy", path);
            return true;
        }, Error_);
    Workspace.Documents.SetActive(active);
    Workspace.RefreshBrowser();
    return Error_.empty();
}
