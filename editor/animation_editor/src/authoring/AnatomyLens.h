#pragma once

#include "authoring/AnatomyAuthoring.h"
#include "authoring/AnatomyBodyProperties.h"
#include "authoring/AnatomyFileProperties.h"
#include "authoring/AnatomyHitProperties.h"
#include "authoring/AnatomyJointProperties.h"
#include "authoring/AnatomyPartProperties.h"
#include "authoring/AnatomyProblemProperties.h"
#include "authoring/AnatomyShapeProperties.h"
#include "authoring/AnatomyStageTool.h"

#include "documents/DocumentRef.h"
#include "workspaces/facets/SelectionFacet.h"

#include <vector>

// The Body lens: the open rig's anatomy made and edited on its character.
class AnatomyLens
{
public:
    AnatomyLens(AnimationPreviewWorkspace& workspace, SkeletonMeshReader meshes, ProjectFileSteps* files);

    // Of the picked part, or of the whole body.
    [[nodiscard]] WorkspaceSelectionFacet Card();
    // The anatomy, then the rig where naming it there is not saved yet.
    [[nodiscard]] std::vector<DocumentRef> Documents() const;
    [[nodiscard]] bool CanDelete() const { return Body.PickedPart().has_value(); }
    void Delete() { Body.RemovePicked(); }
    // From the picked part to the whole body; false when that is what shows.
    bool StepBack();
    [[nodiscard]] AnatomyStageTool& Tool() { return Stage; }

private:
    [[nodiscard]] WorkspaceSelectionFacet PartCard();

    AnatomyAuthoring Body;
    AnatomyBodyProperties Whole;
    AnatomyProblemProperties Problems;
    AnatomyFileProperties File;
    AnatomyPartProperties Part;
    AnatomyShapeProperties Shape;
    AnatomyJointProperties Joint;
    AnatomyHitProperties Hits;
    AnatomyStageTool Stage;
};
