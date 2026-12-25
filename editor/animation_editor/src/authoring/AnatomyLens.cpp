#include "authoring/AnatomyLens.h"

#include "authoring/AnimationPreviewWorkspace.h"
#include "data/DataDocument.h"
#include "text/PathLeaf.h"

#include <format>
#include <optional>
#include <string>
#include <utility>

AnatomyLens::AnatomyLens(AnimationPreviewWorkspace& workspace, SkeletonMeshReader meshes, ProjectFileSteps* files)
    : Body(workspace, std::move(meshes), files)
    , WholeCard(Body)
    , PartCard(Body)
    , Stage(Body)
{
}

WorkspaceSelectionFacet AnatomyLens::Card()
{
    Body.Subject.Refresh();
    const DataDocument* document = Body.Subject.Document();
    const std::string from = document != nullptr ? std::string(PathLeaf(document->VirtualPath())) : std::string{};
    if (!Body.PickedPart())
        return { .Title = WholeCard.Title(),
                 .Subtitle = from,
                 .Actions = document != nullptr ? std::vector<std::string>{ "file.save" } : std::vector<std::string>{},
                 .Sections = { { .Heading = {}, .Source = &WholeCard } } };
    return { .Title = PartCard.Title(),
             .Revision = PartCard.Revision(),
             .Subtitle = from,
             .TitleProperty = { .Source = &PartCard, .Key = std::string(kAnatomyPartName) },
             .Actions = { "edit.delete" },
             .Sections = { { .Heading = {}, .Source = &PartCard } } };
}

std::vector<DocumentRef> AnatomyLens::Documents() const
{
    DataDocumentSet& open = Body.Workspace.Documents;
    std::vector<DocumentRef> documents;
    if (const DataDocument* anatomy = Body.Subject.Document())
        documents.push_back(open.RefOf(*anatomy));
    if (const DataDocument* rig = open.Find(Body.Workspace.Rig.Path); rig != nullptr && rig->IsDirty())
        documents.push_back(open.RefOf(*rig));
    return documents;
}

bool AnatomyLens::StepBack()
{
    const bool was = Body.PickedPart().has_value();
    Body.Pick(std::nullopt);
    return was;
}
