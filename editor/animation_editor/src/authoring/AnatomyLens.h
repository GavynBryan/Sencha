#pragma once

#include "authoring/AnatomyAuthoring.h"
#include "authoring/AnatomyBodyProperties.h"
#include "authoring/AnatomyPartProperties.h"
#include "authoring/AnatomyStageTool.h"

#include "documents/DocumentRef.h"
#include "workspaces/facets/SelectionFacet.h"

#include <vector>

// The Body lens: the open rig's anatomy made and edited on its character.
class AnatomyLens
{
public:
    AnatomyLens(AnimationPreviewWorkspace& workspace, SkeletonMeshReader meshes, ProjectFileSteps* files);

    [[nodiscard]] WorkspaceSelectionFacet Card();
    // The anatomy, then the rig where naming it there is not saved yet.
    [[nodiscard]] std::vector<DocumentRef> Documents() const;
    [[nodiscard]] bool CanDelete() const { return Body.PickedPart().has_value(); }
    void Delete() { Body.RemovePicked(); }
    // From the picked part to the whole body; false when that is what shows.
    bool StepBack();
    [[nodiscard]] AnatomyStageTool& Tool() { return Stage; }

private:
    AnatomyAuthoring Body;
    AnatomyBodyProperties WholeCard;
    AnatomyPartProperties PartCard;
    AnatomyStageTool Stage;
};
