#include "authoring/AnatomyLens.h"

#include "authoring/AnimationPreviewWorkspace.h"
#include "data/DataDocument.h"

#include <map>
#include <optional>
#include <string>
#include <utility>

AnatomyLens::AnatomyLens(AnimationPreviewWorkspace& workspace, SkeletonMeshReader meshes, ProjectFileSteps* files)
    : Body(workspace, std::move(meshes), files)
    , Whole(Body)
    , Problems(Body)
    , File(Body)
    , Part(Body)
    , Shape(Body)
    , Joint(Body)
    , Hits(Body)
    , Stage(Body)
{
}

WorkspaceSelectionFacet AnatomyLens::Card()
{
    Body.Subject.Refresh();
    if (Body.PickedPart())
        return PartCard();
    return { .Title = Whole.Title(),
             .Sections = { { .Heading = {}, .Source = &Whole },
                           { .Heading = {}, .Source = &File },
                           { .Heading = "Problems", .Source = &Problems } } };
}

WorkspaceSelectionFacet AnatomyLens::PartCard()
{
    std::vector<PropertySection> sections{ { .Heading = {}, .Source = &Part },
                                           { .Heading = "Shape", .Source = &Shape },
                                           { .Heading = "Joint", .Source = &Joint },
                                           { .Heading = "Hits", .Source = &Hits } };
    // A click on a ghost may just have made the file, and shows this card and not the body's.
    if (Body.Subject.UnsavedRig() != nullptr)
        sections.insert(sections.begin(), { .Heading = {}, .Source = &File });
    std::map<std::string, std::string> labels;
    if (Body.PartWithPicked())
        labels["edit.delete"] = "Delete Both";
    return { .Title = Part.Title(),
             .Revision = Part.Revision(),
             .TitleProperty = { .Source = &Part, .Key = std::string(kAnatomyPartName) },
             .Actions = { "edit.delete" },
             .ActionLabels = std::move(labels),
             .Sections = std::move(sections) };
}

std::vector<DocumentRef> AnatomyLens::Documents() const
{
    DataDocumentSet& open = Body.Workspace.Documents;
    std::vector<DocumentRef> documents;
    if (const DataDocument* anatomy = Body.Subject.Document())
        documents.push_back(open.RefOf(*anatomy));
    if (const DataDocument* rig = Body.Subject.UnsavedRig())
        documents.push_back(open.RefOf(*rig));
    return documents;
}

bool AnatomyLens::StepBack()
{
    const bool was = Body.PickedPart().has_value();
    Body.Pick(std::nullopt);
    return was;
}
