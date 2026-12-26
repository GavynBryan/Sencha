#pragma once

#include "authoring/AnatomyActs.h"
#include "authoring/AnatomyEditing.h"
#include "authoring/AnatomyPlacement.h"
#include "authoring/AnatomySubject.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

// The open rig's body while it is worked on: what it is, the way it is changed, and what somebody has picked of it.
struct AnatomyAuthoring
{
    AnatomyAuthoring(AnimationPreviewWorkspace& workspace, SkeletonMeshReader meshes, ProjectFileSteps* files);

    [[nodiscard]] const AnatomyCharacter& Character() const { return Subject.Character(); }
    [[nodiscard]] const AnatomyReading& Reading() const { return Subject.Reading(); }
    [[nodiscard]] std::optional<std::size_t> PickedPart() const;
    // What is done to the picked part is done to this one too: the one across from it, while both sides are asked for.
    [[nodiscard]] std::optional<std::size_t> PartWithPicked() const;
    // Of the picked part.
    [[nodiscard]] std::size_t PickedShape() const;
    // To the next of them, or the one before, round to the other end.
    void PickShapeBeside(int steps);
    // The character as it stands on the stage; none while the stage shows another.
    [[nodiscard]] std::optional<PosedCharacter> Posed() const;

    void Pick(std::optional<std::size_t> part);
    // What a click on the character does: picks a part, keeps a ghost or adds a part to a bare limb, and has it picked.
    // `shapes` are the hit part's under the pointer, nearest first: clicked again, the pick goes to the next of them.
    void Take(const AnatomyHit& hit, std::span<const std::size_t> shapes = {});
    // The stage at that clip, stopped at that moment.
    void ShowMoment(const ClipMoment& moment);
    // The part or the ghost under a ray, or the flesh a click there would give a part. The flesh of a part is that part,
    // unless its other side has none and is to have one.
    [[nodiscard]] std::optional<AnatomyHit> HitUnder(const PosedCharacter& posed, const Ray3d& ray);
    // KeepPartsOn these bones, worked out once for each reading.
    [[nodiscard]] const AnatomyKeeping& Keeping(const std::vector<std::uint16_t>& bones);
    // Of a ghost or of flesh.
    [[nodiscard]] std::uint16_t BoneAt(const AnatomyHit& hit) const;
    // What a click there keeps; null on a part, which a click picks.
    [[nodiscard]] const AnatomyKeeping* OfferAt(const AnatomyHit& hit);
    [[nodiscard]] const AnatomyKeeping& OfferOfEveryGhost();
    // False, and nothing done, where the body has no room for it or cannot be written.
    bool Keep(const AnatomyKeeping& keeping);
    // Changes to one part, on both sides where Sides says so, of the open edit. Committing always ends it.
    void PreviewPart(std::size_t part, const AnatomyPartChange& change);
    void CommitPart(std::size_t part, const AnatomyPartChange& change);
    void RemovePicked();

    AnimationPreviewWorkspace& Workspace;
    AnatomySubject Subject;
    AnatomyEditing Editing;
    AnatomySides Sides = AnatomySides::Both;

private:
    // By name, which stands while others come and go.
    std::string Picked;
    std::size_t Shape = 0;

    // Of one reading and one choice of sides.
    struct Worked
    {
        std::uint64_t Reading = 0;
        AnatomySides Sides = AnatomySides::Both;
        std::map<std::vector<std::uint16_t>, AnatomyKeeping> Of{};
    };
    Worked Keepings;
};
