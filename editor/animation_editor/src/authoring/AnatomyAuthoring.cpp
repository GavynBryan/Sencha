#include "authoring/AnatomyAuthoring.h"

#include "authoring/AnatomyChanges.h"
#include "authoring/AnimationPreviewWorkspace.h"
#include "authoring/AnimationTimeline.h"

#include <algorithm>
#include <cstddef>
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

std::optional<std::size_t> AnatomyAuthoring::PartWithPicked() const
{
    const std::optional<std::size_t> part = PickedPart();
    return part && Sides == AnatomySides::Both ? Reading().Across[*part] : std::nullopt;
}

std::size_t AnatomyAuthoring::PickedShape() const
{
    const std::optional<std::size_t> part = PickedPart();
    return part && Shape < Reading().Body.Parts[*part].Shapes.size() ? Shape : 0;
}

void AnatomyAuthoring::PickShapeBeside(int steps)
{
    if (const std::optional<std::size_t> part = PickedPart())
    {
        const auto count = static_cast<std::ptrdiff_t>(Reading().Body.Parts[*part].Shapes.size());
        if (count > 0)
            Shape = static_cast<std::size_t>((static_cast<std::ptrdiff_t>(PickedShape()) + steps % count + count) % count);
    }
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
    Editing.ForgetError();
}

void AnatomyAuthoring::ShowMoment(const ClipMoment& moment)
{
    if (Workspace.AuditionClip(moment.Path))
        AnimationTimeline(Workspace).Scrub(moment.Seconds);
}

std::optional<AnatomyHit> AnatomyAuthoring::HitUnder(const PosedCharacter& posed, const Ray3d& ray)
{
    const std::optional<AnatomyHit> hit = HitOnBody(posed, Reading(), ray);
    if (!hit || hit->What != AnatomyHit::Kind::Flesh)
        return hit;
    const std::vector<std::optional<std::uint16_t>>& bones = Reading().Bones;
    const auto part = std::ranges::find(bones, std::optional(BoneAt(*hit)));
    if (part == bones.end() || !OfferAt(*hit)->Asked.empty())
        return hit;
    return AnatomyHit{ .What = AnatomyHit::Kind::Part, .Index = static_cast<std::size_t>(part - bones.begin()) };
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
    const std::string bone = Character().Skeleton.Joints[BoneAt(hit)].Name;
    if (!Keep(*OfferAt(hit)))
        return;
    Subject.Refresh();
    Pick(PartOnBone(Reading().Body, bone));
}

const AnatomyKeeping& AnatomyAuthoring::Keeping(const std::vector<std::uint16_t>& bones)
{
    if (Keepings.Reading != Subject.ReadingCount() || Keepings.Sides != Sides)
        Keepings = { .Reading = Subject.ReadingCount(), .Sides = Sides };
    const auto known = Keepings.Of.find(bones);
    return known != Keepings.Of.end()
             ? known->second
             : Keepings.Of.emplace(bones, KeepPartsOn(Character(), Reading(), bones, Sides)).first->second;
}

std::uint16_t AnatomyAuthoring::BoneAt(const AnatomyHit& hit) const
{
    return hit.What == AnatomyHit::Kind::Guess ? Reading().Guess.Parts[hit.Index].Bone
                                               : static_cast<std::uint16_t>(hit.Index);
}

const AnatomyKeeping* AnatomyAuthoring::OfferAt(const AnatomyHit& hit)
{
    return hit.What == AnatomyHit::Kind::Part ? nullptr : &Keeping({ BoneAt(hit) });
}

const AnatomyKeeping& AnatomyAuthoring::OfferOfEveryGhost()
{
    std::vector<std::uint16_t> bones;
    for (const std::size_t ghost : Reading().Ghosts)
        bones.push_back(Reading().Guess.Parts[ghost].Bone);
    return Keeping(bones);
}

bool AnatomyAuthoring::Keep(const AnatomyKeeping& keeping)
{
    return keeping.HasRoom && Editing.Step(keeping.Body);
}

void AnatomyAuthoring::PreviewPart(std::size_t part, const AnatomyPartChange& change)
{
    if (Editing.IsOpen())
        Editing.Preview(ChangePart(Character(), Editing.Before(), part, change, Sides));
}

void AnatomyAuthoring::CommitPart(std::size_t part, const AnatomyPartChange& change)
{
    if (Editing.IsOpen())
        (void)Editing.Commit(ChangePart(Character(), Editing.Before(), part, change, Sides));
    else
        Editing.Cancel();
}

void AnatomyAuthoring::RemovePicked()
{
    if (const std::optional<std::size_t> part = PickedPart())
        (void)Editing.Step(RemovePart(Character(), Reading().Body, *part, Sides));
    Picked.clear();
}
