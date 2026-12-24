#include "authoring/AnimationClipEventsSet.h"

#include "text/PathLeaf.h"

#include <assets/cook/AssetImporter.h>
#include <assets/cook/MeshImportSettings.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetIdentity.h>
#include <core/assets/ContentFolder.h>
#include <core/assets/LooseFile.h>

#include <algorithm>
#include <format>

AnimationClipEventsSet::AnimationClipEventsSet(RuntimeAssets& assets, DocumentSourceSet& sources)
    : Assets(assets)
    , Sources(sources)
{
    Sources.AddSource(*this);
}

AnimationClipEventsSet::~AnimationClipEventsSet()
{
    Sources.RemoveSource(*this);
}

AnimationClipEventsDocument* AnimationClipEventsSet::OpenOrFocus(const std::string& clipPath, std::string& error)
{
    if (AnimationClipEventsDocument* open = Find(clipPath))
    {
        ActiveClipPath = clipPath;
        return open;
    }
    const std::optional<MeshClipSource> source = MeshClipSourceOf(clipPath);
    const AssetRecord* record = Assets.Registry.FindByPath(clipPath);
    if (!source || record == nullptr)
    {
        error = "Events are authored on a clip cooked from a mesh source in this project.";
        return nullptr;
    }
    // The clip is cooked under its content root; the sidecar sits beside the source in that root.
    std::filesystem::path root;
    for (std::filesystem::path at = LooseFileOf(*record); at.has_parent_path() && at != at.parent_path();
         at = at.parent_path())
        if (at.filename() == kCookedCacheDirName)
        {
            root = at.parent_path();
            break;
        }
    if (root.empty())
    {
        error = std::format("'{}' was not cooked into a content root, so its source cannot be found.", clipPath);
        return nullptr;
    }
    std::unique_ptr<AnimationClipEventsDocument> document = AnimationClipEventsDocument::Open(
        clipPath, root / (source->SourceRelPath + std::string(kAssetSidecarSuffix)), &error);
    if (document == nullptr)
        return nullptr;
    // Its path read when it steps: its source may have moved since.
    document->ObserveSteps([this, held = document.get()] { Sources.Record(RefOf(*held)); });
    Open.push_back(std::move(document));
    ActiveClipPath = clipPath;
    return Open.back().get();
}

AnimationClipEventsDocument* AnimationClipEventsSet::Find(std::string_view clipPath)
{
    for (const auto& document : Open)
        if (document->ClipPath() == clipPath)
            return document.get();
    return nullptr;
}

std::uint32_t AnimationClipEventsSet::Add(AnimationClipEventsDocument& document, AnimationClipEvent event)
{
    const std::uint32_t key = document.Add(std::move(event));
    Changed(document);
    return key;
}

void AnimationClipEventsSet::Remove(AnimationClipEventsDocument& document, std::uint32_t key)
{
    document.Remove(key);
    Changed(document);
}

void AnimationClipEventsSet::Replace(AnimationClipEventsDocument& document, AnimationClipEvent event)
{
    document.Replace(std::move(event));
    Changed(document);
}

void AnimationClipEventsSet::PreviewTime(AnimationClipEventsDocument& document, std::uint32_t key, double time)
{
    const AnimationClipEvent* event = document.Find(key);
    if (event == nullptr)
        return;
    if (!document.IsEditing())
        document.BeginEdit(key);
    AnimationClipEvent moved = *event;
    moved.Time = static_cast<float>(std::clamp(time, 0.0, 1.0));
    document.PreviewEdit(std::move(moved));
}

bool AnimationClipEventsSet::Close(std::string_view clipPath, DirtyDisposition disposition, std::string& error)
{
    AnimationClipEventsDocument* document = Find(clipPath);
    if (document == nullptr)
        return true;
    if (document->IsDirty() || document->IsEditing())
    {
        if (disposition == DirtyDisposition::Refuse)
        {
            error = std::format("{} has unsaved changes.", DocumentLabel(clipPath));
            return false;
        }
        if (disposition == DirtyDisposition::Discard)
        {
            DiscardDocument(clipPath);
            return true;
        }
        if (const DocumentSaveResult saved = Sources.Save(RefOf(*document)); saved.Status != DocumentSaveStatus::Saved)
        {
            error = saved.Error;
            return false;
        }
    }
    Drop(clipPath);
    return true;
}

void AnimationClipEventsSet::CommitEdit(AnimationClipEventsDocument& document)
{
    if (!document.IsEditing())
        return;
    document.CommitEdit();
    Changed(document);
}

void AnimationClipEventsSet::CancelEdit(AnimationClipEventsDocument& document)
{
    if (!document.IsEditing())
        return;
    document.CancelEdit();
    Changed(document);
}

void AnimationClipEventsSet::Changed(AnimationClipEventsDocument& document)
{
    if (document.IsEditing())
        return;
    const bool clipChanged = Push(document);
    if (Observer)
        Observer(document, clipChanged);
}

bool AnimationClipEventsSet::PushWaiting()
{
    bool changed = false;
    for (const auto& document : Open)
    {
        const ClipEventsPreviewState* state = PreviewStateOf(*document);
        if (state != nullptr && state->Status == ClipEventsPreviewStatus::ClipNotLoaded && !document->IsEditing()
            && Assets.AnimationClips.Get(Assets.AnimationClips.Find(document->ClipPath())) != nullptr)
            changed = Push(*document) || changed;
    }
    return changed;
}

const ClipEventsPreviewState* AnimationClipEventsSet::PreviewStateOf(const AnimationClipEventsDocument& document) const
{
    const auto found = States.find(&document);
    return found == States.end() ? nullptr : &found->second;
}

void AnimationClipEventsSet::AppendChangedDocuments(std::vector<DocumentRef>& out)
{
    for (const auto& document : Open)
        if (document->IsDirty() || document->IsEditing())
            out.push_back(RefOf(*document));
}

std::string AnimationClipEventsSet::DocumentLabel(std::string_view key) const
{
    return std::string(PathLeaf(key)) + " events";
}

DocumentSaveResult AnimationClipEventsSet::SaveDocument(std::string_view key)
{
    AnimationClipEventsDocument* document = Find(key);
    if (document == nullptr)
        return { {}, DocumentSaveStatus::Failed, "That document is not open." };
    CommitEdit(*document);
    std::string error;
    if (document->Save(&error))
        return { {}, DocumentSaveStatus::Saved, {} };
    return { {}, document->IsExternallyModified() ? DocumentSaveStatus::Conflict : DocumentSaveStatus::Failed,
             std::move(error) };
}

bool AnimationClipEventsSet::SettleDocument(std::string_view key, ConflictChoice choice, std::string& error)
{
    AnimationClipEventsDocument* document = Find(key);
    if (document == nullptr)
    {
        error = "That document is not open.";
        return false;
    }
    if (choice == ConflictChoice::KeepMine)
        return document->SaveOverFile(&error);
    if (!document->AdoptFileVersion(&error))
        return false;
    Changed(*document);
    return true;
}

void AnimationClipEventsSet::StepDocument(std::string_view key, DocumentStep step)
{
    AnimationClipEventsDocument* document = Find(key);
    if (document == nullptr)
        return;
    step == DocumentStep::Undo ? document->Undo() : document->Redo();
    Changed(*document);
    ActiveClipPath = std::string(key);
}

void AnimationClipEventsSet::CancelDocumentEdits()
{
    for (const auto& document : Open)
        CancelEdit(*document);
}

void AnimationClipEventsSet::DiscardDocument(std::string_view key)
{
    const auto it = std::find_if(Open.begin(), Open.end(),
                                 [&](const auto& document) { return document->ClipPath() == key; });
    if (it == Open.end())
        return;
    AnimationClipEventsDocument& document = **it;
    CancelEdit(document);
    // The resident clip plays the committed events; the file's version goes
    // back into it before the document goes.
    std::string error;
    if (document.IsDirty() && document.AdoptFileVersion(&error))
        Changed(document);
    Drop(key);
}

void AnimationClipEventsSet::Drop(std::string_view clipPath)
{
    const auto it = std::find_if(Open.begin(), Open.end(),
                                 [&](const auto& document) { return document->ClipPath() == clipPath; });
    if (it == Open.end())
        return;
    Sources.ForgetDocument(RefOf(**it));
    States.erase(it->get());
    if (ActiveClipPath == clipPath)
        ActiveClipPath.clear();
    Open.erase(it);
}

bool AnimationClipEventsSet::Push(AnimationClipEventsDocument& document)
{
    ClipEventsPreviewState& state = States[&document];
    const AnimationClipHandle clip = Assets.AnimationClips.Find(document.ClipPath());
    const AnimationClipData* current = Assets.AnimationClips.Get(clip);
    if (current == nullptr)
    {
        state = { ClipEventsPreviewStatus::ClipNotLoaded, {} };
        return false;
    }
    if (const std::vector<std::string> problems = document.Problems(); !problems.empty())
    {
        state = { ClipEventsPreviewStatus::KeptLastValid, problems.front() };
        return false;
    }
    AnimationClipData working = *current;
    working.Events = document.CookedOrder();
    if (!Assets.AnimationClips.ReloadInPlace(clip, std::move(working)))
    {
        state = { ClipEventsPreviewStatus::Refused, {} };
        return false;
    }
    state = { ClipEventsPreviewStatus::Current, {} };
    return true;
}

bool AnimationClipEventsSet::HoldsFile(const std::filesystem::path& file) const
{
    // The sidecar need not exist yet, so it is compared by where it would be.
    std::error_code ec;
    const std::filesystem::path sidecar = std::filesystem::weakly_canonical(SidecarOf(file), ec);
    return std::ranges::any_of(Open, [&](const auto& document) {
        const std::filesystem::path held = std::filesystem::weakly_canonical(document->SidecarPath(), ec);
        return held == sidecar || held == std::filesystem::weakly_canonical(file, ec);
    });
}

void AnimationClipEventsSet::FileMoved(const MovedFile& moved)
{
    const std::string parts = moved.FromAsset + "#";
    for (const std::unique_ptr<AnimationClipEventsDocument>& document : Open)
    {
        if (!document->ClipPath().starts_with(parts))
            continue;
        const std::string from = document->ClipPath();
        std::string to = moved.ToAsset + from.substr(moved.FromAsset.size());
        document->MoveTo(to, SidecarOf(moved.To));
        if (ActiveClipPath == from)
            ActiveClipPath = to;
        Sources.Rekey({ this, from }, std::move(to));
    }
}
