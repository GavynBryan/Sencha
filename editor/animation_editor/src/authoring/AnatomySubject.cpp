#include "authoring/AnatomySubject.h"

#include "authoring/AnimationClipName.h"
#include "authoring/AnimationPreviewWorkspace.h"
#include "data/DataDocument.h"

#include <anim/AnimRigData.h>
#include <anim/AnimationClipCache.h>
#include <anim/SkeletonCache.h>
#include <core/assets/AssetRefCodec.h>

#include <algorithm>
#include <format>
#include <utility>

namespace
{
std::vector<std::string> RegionsIn(const AnimationPreviewWorkspace& workspace)
{
    std::vector<std::string> regions;
    for (const std::string& path : workspace.Content.OfSubtype(kAnatomyType))
        if (const std::optional<JsonValue> data = workspace.Documents.Store().ComposedData(path))
            for (const AnatomyPart& part : ReadAnatomy(*data).Parts)
                for (const AnatomyShape& shape : part.Shapes)
                    if (!shape.Region.empty())
                        regions.push_back(shape.Region);
    std::ranges::sort(regions);
    regions.erase(std::ranges::unique(regions).begin(), regions.end());
    return regions;
}
} // namespace

AnatomySubject::AnatomySubject(AnimationPreviewWorkspace& workspace, SkeletonMeshReader meshes)
    : Workspace(workspace)
    , Meshes(std::move(meshes))
{
    Observing = Workspace.Documents.Store().OnChanged([this](DataDocument& document, bool) {
        Changes += document.VirtualPath() == AnatomyPath ? 1u : 0u;
    });
}

AnatomySubject::~AnatomySubject()
{
    Workspace.Documents.Store().Unobserve(Observing);
}

DataDocument* AnatomySubject::Document() const
{
    return AnatomyPath.empty() ? nullptr : Workspace.Documents.Find(AnatomyPath);
}

const DataDocument* AnatomySubject::UnsavedRig() const
{
    const DataDocument* rig = Workspace.Documents.Find(Workspace.Rig.Path);
    return rig != nullptr && rig->IsDirty() ? rig : nullptr;
}

bool AnatomySubject::IsOnStage() const
{
    return !Character_.Skeleton.Joints.empty() && Workspace.Audition.Session.SkeletonPath() == From.Skeleton
        && Workspace.Viewport.Model().size() == Character_.Skeleton.Joints.size();
}

AnatomySubject::Source AnatomySubject::SourceNow() const
{
    const AnimRigData* rig = Workspace.Rig.Data();
    std::vector<std::string> clips;
    if (const AnimBoundRig* bound = Workspace.Rig.Simulation.Rig())
        for (const AnimBoundContent& content : bound->Contents)
            if (content.IsClip())
                clips.push_back(content.Path);
    return { .Rig = Workspace.Rig.Path, .Skeleton = rig != nullptr ? rig->SkeletonPath : std::string{},
             .Mesh = Workspace.Audition.MeshPath, .Clips = std::move(clips) };
}

std::vector<NamedClip> AnatomySubject::RigClips() const
{
    std::vector<NamedClip> clips;
    if (const AnimBoundRig* rig = Workspace.Rig.Simulation.Rig())
        for (const AnimBoundContent& content : rig->Contents)
            if (const AnimationClipData* clip = content.IsClip() ? Workspace.Clips().Get(content.Clip) : nullptr;
                clip != nullptr && clip->SkeletonPath == From.Skeleton)
                clips.push_back({ .Name = std::string(AnimationClipName(content.Path)), .Path = content.Path, .Clip = clip });
    return clips;
}

std::string AnatomySubject::NamedInRig() const
{
    const DataDocument* rig = Workspace.Documents.Find(Workspace.Rig.Path);
    if (rig == nullptr)
        return Workspace.Rig.Data() != nullptr ? Workspace.Rig.Data()->AnatomyPath : std::string{};
    // Nothing is composed while what the rig extends cannot be read.
    const JsonValue* named = rig->ComposedData().Find("anatomy");
    if (named == nullptr && rig->Data() != nullptr)
        named = rig->Data()->Find("anatomy");
    const std::optional<AssetRef> reference = named != nullptr ? AssetRefFromJson(*named) : std::nullopt;
    return reference ? Workspace.Documents.Store().Current(*reference).Path : std::string{};
}

void AnatomySubject::ReadCharacter(const Source& before)
{
    BoundFlesh flesh = std::move(Character_.Flesh);
    Character_ = {};
    Reading_ = {};
    Read.reset();
    Missing_.clear();
    const SkeletonData* skeleton = Workspace.Skeletons().Get(Workspace.Skeletons().Find(From.Skeleton));
    if (From.Rig.empty())
        Missing_ = "Open a rig to see its character's body.";
    else if (skeleton == nullptr)
        Missing_ = "The rig names no skeleton that loads, so there is nothing to give a body.";
    if (!Missing_.empty())
        return;
    if (before.Skeleton != From.Skeleton || before.Mesh != From.Mesh)
    {
        SkeletonMesh mesh = Meshes(From.Skeleton, From.Mesh);
        if (From.Mesh.empty() && !mesh.Path.empty() && Workspace.Audition.SelectMesh(mesh.Path))
            From.Mesh = mesh.Path;
        flesh = std::move(mesh.Flesh);
    }
    Character_ = MakeAnatomyCharacter(*skeleton, std::move(flesh), RigClips());
    Regions = RegionsIn(Workspace);
}

void AnatomySubject::OpenAnatomy(const std::string& path)
{
    AnatomyPath = path;
    Missing_.clear();
    if (path.empty() || Workspace.Documents.Find(path) != nullptr)
        return;
    const std::size_t active = Workspace.Documents.ActiveIndex();
    std::string error;
    if (Workspace.Documents.OpenOrFocus(path, error) == nullptr)
        Missing_ = std::format("The rig's body did not open: {}", error);
    else
        Workspace.Documents.SetActive(active);
}

void AnatomySubject::Refresh()
{
    if (Source now = SourceNow(); now != From)
        ReadCharacter(std::exchange(From, std::move(now)));
    if (Character_.Skeleton.Joints.empty())
        return;
    if (const std::string path = NamedInRig();
        path != AnatomyPath || (!path.empty() && Missing_.empty() && Document() == nullptr))
        OpenAnatomy(path);

    const DataDocument* document = Document();
    const Seen now{ .Path = AnatomyPath, .Revision = document != nullptr ? document->Revision() + 1 : 0,
                    .Changes = Changes, .Fineness = Fineness_ };
    if (now == Read)
        return;
    const bool sameCharacter = !Reading_.Guess.Parts.empty();
    Read = now;
    ++Readings;
    AnatomyData body = document != nullptr ? ReadAnatomy(document->ComposedData()) : AnatomyData{};
    Reading_ = ReadBody(Character_, std::move(body), Fineness_, sameCharacter ? &Reading_ : nullptr);
}
