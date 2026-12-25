#pragma once

#include "authoring/AnatomyActs.h"
#include "authoring/AnatomyEditing.h"
#include "authoring/AnatomyPlacement.h"
#include "authoring/AnatomySubject.h"

#include <cstddef>
#include <optional>
#include <span>
#include <string>

// The open rig's body while it is worked on: what it is, the way it is changed, and what somebody has picked of it.
struct AnatomyAuthoring
{
    AnatomyAuthoring(AnimationPreviewWorkspace& workspace, SkeletonMeshReader meshes, ProjectFileSteps* files);

    [[nodiscard]] const AnatomyCharacter& Character() const { return Subject.Character(); }
    [[nodiscard]] const AnatomyReading& Reading() const { return Subject.Reading(); }
    [[nodiscard]] std::optional<std::size_t> PickedPart() const;
    // Of the picked part.
    [[nodiscard]] std::size_t PickedShape() const;
    // The character as it stands on the stage; none while the stage shows another.
    [[nodiscard]] std::optional<PosedCharacter> Posed() const;

    void Pick(std::optional<std::size_t> part);
    // What a click on the character does: picks a part, keeps a ghost or adds a part to a bare limb, and has it picked.
    // `shapes` are the hit part's under the pointer, nearest first: clicked again, the pick goes to the next of them.
    void Take(const AnatomyHit& hit, std::span<const std::size_t> shapes = {});
    void Keep(std::span<const std::size_t> guesses);
    void RemovePicked();

    AnimationPreviewWorkspace& Workspace;
    AnatomySubject Subject;
    AnatomyEditing Editing;
    AnatomySides Sides = AnatomySides::Both;

private:
    // By name, which stands while others come and go.
    std::string Picked;
    std::size_t Shape = 0;
};
