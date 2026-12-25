#include "authoring/AnatomyAuthoring.h"

#include "authoring/AnatomyChanges.h"
#include "authoring/AnimationPreviewWorkspace.h"

#include <algorithm>
#include <utility>

AnatomyAuthoring::AnatomyAuthoring(AnimationPreviewWorkspace& workspace, SkeletonMeshReader meshes,
                                   ProjectFileSteps* files)
    : Workspace(workspace)
    , Subject(workspace, std::move(meshes))
    , Editing(workspace, Subject, files)
{
}

std::optional<std::size_t> AnatomyAuthoring::PickedPart() const
{
    return Picked.empty() ? std::nullopt : PartNamed(Reading().Body, Picked);
}

std::size_t AnatomyAuthoring::PickedShape() const
{
    const std::optional<std::size_t> part = PickedPart();
    return part && Shape < Reading().Body.Parts[*part].Shapes.size() ? Shape : 0;
}

std::optional<PosedCharacter> AnatomyAuthoring::Posed() const
{
    if (!Subject.IsOnStage())
        return std::nullopt;
    return PosedCharacter{ .Character = Character(), .Model = Workspace.Viewport.Model() };
}

void AnatomyAuthoring::Pick(std::optional<std::size_t> part)
{
    Picked = part ? Reading().Body.Parts[*part].Name : std::string{};
    Shape = 0;
}

void AnatomyAuthoring::Take(const AnatomyHit& hit, std::span<const std::size_t> shapes)
{
    if (hit.What == AnatomyHit::Kind::Part)
    {
        const auto now = PickedPart() == hit.Index ? std::ranges::find(shapes, PickedShape()) : shapes.end();
        Pick(hit.Index);
        if (!shapes.empty())
            Shape = now == shapes.end() || now + 1 == shapes.end() ? shapes.front() : *(now + 1);
        return;
    }
    if (HoldsNoMoreParts(Reading().Body))
        return;
    const auto bone = hit.What == AnatomyHit::Kind::Guess ? Reading().Guess.Parts[hit.Index].Bone
                                                       : static_cast<std::uint16_t>(hit.Index);
    if (hit.What == AnatomyHit::Kind::Guess)
        Keep({ &hit.Index, 1 });
    else
        Editing.Step(AddPartOn(Character(), Reading(), bone, Sides));
    Subject.Refresh();
    Pick(PartOnBone(Reading().Body, Character().Skeleton.Joints[bone].Name));
}

void AnatomyAuthoring::Keep(std::span<const std::size_t> guesses)
{
    Editing.Step(KeepGuesses(Character(), Reading(), guesses, Sides));
}

void AnatomyAuthoring::RemovePicked()
{
    if (const std::optional<std::size_t> part = PickedPart())
        Editing.Step(RemovePart(Character(), Reading().Body, *part, Sides));
    Picked.clear();
}
