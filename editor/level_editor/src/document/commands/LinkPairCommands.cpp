#include "LinkPairCommands.h"

#include "commands/CompositeCommand.h"
#include "document/EditorDocument.h"
#include "document/EditorEntityRecipe.h"
#include "document/EditorScene.h"
#include "document/EntityBranches.h"
#include "document/LinkAuthoring.h"
#include "document/WorldDocument.h"
#include "document/commands/DeleteEntityCommand.h"
#include "document/commands/PlaceEntityCommand.h"
#include "document/commands/ValueCommand.h"
#include "selection/SelectableRef.h"
#include "selection/SelectionService.h"
#include "selection/commands/SelectCommand.h"

#include <math/Angle.h>

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>

namespace
{
constexpr std::string_view kApertureName = "Link Aperture";
constexpr std::string_view kLinkName = "Link";

// Opens a closed zone first: an edit of the pair needs both ends.
LinkEnd OpenLinkEnd(WorldDocument& world, ZoneId zone, PersistentEntityId aperture)
{
    if (zone.IsValid() && !world.IsZoneOpen(zone))
        (void)world.LoadZone(zone);
    return FindLinkEnd(world, zone, aperture);
}

struct FoundLink
{
    EntityId Entity;
    WorldLink Value;
};

std::optional<FoundLink> FindWorldLink(WorldDocument& world, PersistentEntityId link)
{
    const EditorScene& scene = world.LinkHostDocument().GetScene();
    const EntityId entity = scene.EntityWithPersistentId(link);
    const WorldLink* value = entity.IsValid() ? scene.GetRegistry().Components.TryGet<WorldLink>(entity) : nullptr;
    if (value == nullptr)
        return std::nullopt;
    return FoundLink{ entity, *value };
}

std::optional<ApertureValue> ApertureValueOf(const EditorScene& scene, EntityId entity)
{
    if (!entity.IsValid())
        return std::nullopt;
    const LinkAperture* aperture = scene.GetRegistry().Components.TryGet<LinkAperture>(entity);
    const Transform3f* frame = scene.TryGetWorldTransform(entity);
    if (aperture == nullptr || frame == nullptr)
        return std::nullopt;
    return ApertureValue{ *frame, aperture->HalfExtents };
}

// The placements of one pair edit. The last one added in the focused document
// takes the selection and goes last, so nothing placed after it is selected in
// a document the selection does not address.
class PairPlacements
{
public:
    PairPlacements(WorldDocument& world, SelectionService* selection)
        : Focus(world.FocusDocument())
        , Selection(selection)
    {
    }

    void Add(EntitySnapshot snapshot, EditorDocument& document)
    {
        Placements.push_back({ std::move(snapshot), &document });
    }

    [[nodiscard]] std::unique_ptr<ICommand> Command()
    {
        std::size_t selected = Placements.size();
        for (std::size_t i = 0; i < Placements.size(); ++i)
            if (Placements[i].Document == &Focus)
                selected = i;
        std::vector<std::unique_ptr<ICommand>> commands;
        for (std::size_t i = 0; i < Placements.size(); ++i)
            if (i != selected)
                commands.push_back(Place(Placements[i], nullptr));
        if (selected < Placements.size())
            commands.push_back(Place(Placements[selected], Selection));
        return std::make_unique<CompositeCommand>(std::move(commands));
    }

private:
    struct Placement
    {
        EntitySnapshot Snapshot;
        EditorDocument* Document = nullptr;
    };

    static std::unique_ptr<ICommand> Place(Placement& placement, SelectionService* selection)
    {
        return std::make_unique<PlaceEntityCommand>(std::move(placement.Snapshot), *placement.Document, selection);
    }

    EditorDocument& Focus;
    SelectionService* Selection = nullptr;
    std::vector<Placement> Placements;
};

class SetAperturesCommand final : public ICommand
{
public:
    explicit SetAperturesCommand(std::vector<ApertureEdit> edits)
        : Edits(std::move(edits))
    {
    }

    void Execute() override { Apply(true); }
    void Undo() override { Apply(false); }

private:
    void Apply(bool after)
    {
        ApplyApertureEdits(Edits, after);
        for (std::size_t i = 0; i < Edits.size(); ++i)
            if (i == 0 || Edits[i].Document != Edits[0].Document)
                Edits[i].Document->MarkDirty();
    }

    std::vector<ApertureEdit> Edits;
};

std::unique_ptr<ICommand> Composite(std::vector<std::unique_ptr<ICommand>> commands)
{
    return std::make_unique<CompositeCommand>(std::move(commands));
}
} // namespace

PlacedLink MakePlaceLinkCommand(WorldDocument& world, const LinkApertureSite& a, const LinkApertureSite& b,
                                std::uint32_t directions, SelectionService* selection)
{
    EditorDocument* documentA = world.ZoneDocument(a.Zone);
    EditorDocument* documentB = world.ZoneDocument(b.Zone);
    if (documentA == nullptr || documentB == nullptr)
        return {};
    EditorDocument& host = world.LinkHostDocument();

    PlacedLink placed{ .Command = nullptr,
                       .Link = host.GetScene().MintPersistentId(),
                       .ApertureA = documentA->GetScene().MintPersistentId(),
                       .ApertureB = documentB->GetScene().MintPersistentId() };
    std::unordered_set<std::string> claimed;
    const std::string nameA = documentA->GetScene().NextEntityName(kApertureName, &claimed);
    if (documentA == documentB)
        claimed.insert(nameA);
    const std::string nameB = documentB->GetScene().NextEntityName(kApertureName, &claimed);

    WorldLink link;
    link.Id = world.MintLinkId();
    link.ZoneA = a.Zone;
    link.ZoneB = b.Zone;
    link.Directions = directions;
    link.EndpointA.Target = placed.ApertureA;
    link.EndpointB.Target = placed.ApertureB;

    PairPlacements placements(world, selection);
    placements.Add(WorldLinkSnapshot(world, link, placed.Link, host.GetScene().NextEntityName(kLinkName)), host);
    placements.Add(LinkApertureSnapshot(world, b.Frame, b.HalfExtents, placed.ApertureB, nameB), *documentB);
    placements.Add(LinkApertureSnapshot(world, a.Frame, a.HalfExtents, placed.ApertureA, nameA), *documentA);
    placed.Command = placements.Command();
    return placed;
}

PlacedLink MakeLinkBetweenFaces(WorldDocument& world, const ZoneLinkFace& a, const ZoneLinkFace& b,
                                std::uint32_t directions, SelectionService* selection)
{
    const std::array<ApertureFit, 2> fits = FitLinkToFaces(a.Face, b.Face);
    return MakePlaceLinkCommand(world, { a.Zone, fits[0].Frame, fits[0].HalfExtents },
                                { b.Zone, fits[1].Frame, fits[1].HalfExtents }, directions, selection);
}

std::unique_ptr<ICommand> MakeSetWorldLinkCommand(WorldDocument& world, PersistentEntityId link, WorldLink before,
                                                  WorldLink after)
{
    EditorDocument& host = world.LinkHostDocument();
    return std::make_unique<ValueCommand<WorldLink>>(
        std::move(before), std::move(after),
        [&scene = host.GetScene(), link](const WorldLink& value) {
            scene.SetComponent(scene.EntityWithPersistentId(link), value);
        },
        host);
}

std::vector<ApertureEdit> LinkedApertures(WorldDocument& world, EditorDocument& document, PersistentEntityId aperture)
{
    const EditorScene& scene = document.GetScene();
    const EntityId entity = scene.EntityWithPersistentId(aperture);
    const std::optional<ApertureValue> value = ApertureValueOf(scene, entity);
    if (!value.has_value())
        return {};
    std::vector<ApertureEdit> edits{
        ApertureEdit{ .Document = &document, .Aperture = aperture, .Before = *value, .After = *value } };

    const std::span<const ApertureClaim> claims = world.ApertureClaims(aperture);
    if (claims.size() != 1)
        return edits;
    const LinkEnd partner = OpenLinkEnd(world, claims.front().PartnerZone(), claims.front().Partner());
    if (!partner.Loaded() || (partner.Document == &document && partner.Entity == entity))
        return edits;
    if (const std::optional<ApertureValue> other = ApertureValueOf(partner.Document->GetScene(), partner.Entity))
        edits.push_back(
            { .Document = partner.Document, .Aperture = claims.front().Partner(), .Before = *other, .After = *other });
    return edits;
}

void ResizeLinkedApertures(std::span<ApertureEdit> edits, Vec2d offset, Vec2d halfExtents)
{
    if (edits.empty())
        return;
    Transform3f edited = edits.front().Before.Frame;
    Transform3f partner = edits.back().Before.Frame;
    ShiftLinkedApertures(edited, partner, offset);
    edits.front().After = { edited, halfExtents };
    if (edits.size() > 1)
        edits.back().After = { partner, halfExtents };
}

void ApplyApertureEdits(std::span<const ApertureEdit> edits, bool after)
{
    for (const ApertureEdit& edit : edits)
    {
        EditorScene& scene = edit.Document->GetScene();
        const EntityId entity = scene.EntityWithPersistentId(edit.Aperture);
        const LinkAperture* aperture =
            entity.IsValid() ? scene.GetRegistry().Components.TryGet<LinkAperture>(entity) : nullptr;
        if (aperture == nullptr)
            continue;
        const ApertureValue& value = after ? edit.After : edit.Before;
        LinkAperture sized = *aperture;
        sized.HalfExtents = value.HalfExtents;
        scene.SetComponent(entity, sized);
        scene.SetWorldTransform(entity, value.Frame);
    }
    // Validation and the other end read world transforms next.
    for (std::size_t i = 0; i < edits.size(); ++i)
        if (i == 0 || edits[i].Document != edits[0].Document)
            edits[i].Document->GetScene().RefreshDerivedTransforms();
}

std::unique_ptr<ICommand> MakeSetAperturesCommand(std::vector<ApertureEdit> edits)
{
    if (edits.empty())
        return nullptr;
    return std::make_unique<SetAperturesCommand>(std::move(edits));
}

std::unique_ptr<ICommand> MakeQuarterTurnApertureCommand(EditorDocument& document, PersistentEntityId aperture)
{
    const EditorScene& scene = document.GetScene();
    const std::optional<ApertureValue> before = ApertureValueOf(scene, scene.EntityWithPersistentId(aperture));
    if (!before.has_value())
        return nullptr;
    ApertureValue after = *before;
    after.Frame.Rotation = before->Frame.Rotation * Quatf::FromAxisAngle(-Vec3d::Forward(), ToRadians(90.0f));
    return MakeSetAperturesCommand(
        { ApertureEdit{ .Document = &document, .Aperture = aperture, .Before = *before, .After = after } });
}

std::unique_ptr<ICommand> MakeDuplicateLinkPairCommand(WorldDocument& world, PersistentEntityId link,
                                                       SelectionService& selection)
{
    const std::optional<FoundLink> found = FindWorldLink(world, link);
    if (!found.has_value())
        return nullptr;
    const LinkEnd endA = OpenLinkEnd(world, found->Value.ZoneA, found->Value.EndpointA.Target);
    const LinkEnd endB = OpenLinkEnd(world, found->Value.ZoneB, found->Value.EndpointB.Target);
    if (!endA.Loaded() || !endB.Loaded() || (endA.Document == endB.Document && endA.Entity == endB.Entity))
        return nullptr;

    // Copies take their identities at capture, so the link's copy can name
    // the apertures' copies before any of them is made.
    std::vector<BranchCopy> apertureCopies;
    std::vector<CopiedIdentity> copied;
    const auto capture = [&](const LinkEnd& end, std::span<const EntityId> entities) {
        BranchCopy copy = CaptureBranchCopy(*end.Document, entities, DuplicateBranchPolicy::EntityOnly, {});
        for (std::size_t i = 0; i < copy.CopyIds.size(); ++i)
            copied.push_back({ copy.SourceIds[i], copy.CopyIds[i] });
        apertureCopies.push_back(std::move(copy));
    };
    if (endA.Document == endB.Document)
        capture(endA, std::array{ endA.Entity, endB.Entity });
    else
    {
        capture(endA, std::span(&endA.Entity, 1));
        capture(endB, std::span(&endB.Entity, 1));
    }
    EditorDocument& host = world.LinkHostDocument();
    BranchCopy linkCopy = CaptureBranchCopy(host, std::span(&found->Entity, 1), DuplicateBranchPolicy::EntityOnly,
                                            [&world, &copied](std::vector<EntitySnapshot>& snapshots) {
                                                RemapWorldConnectionDuplicateSnapshots(world, snapshots, copied);
                                            });

    PairPlacements placements(world, &selection);
    placements.Add(std::move(linkCopy.Snapshots.front()), host);
    if (endA.Document == endB.Document)
    {
        placements.Add(std::move(apertureCopies[0].Snapshots[1]), *endB.Document);
        placements.Add(std::move(apertureCopies[0].Snapshots[0]), *endA.Document);
    }
    else
    {
        placements.Add(std::move(apertureCopies[1].Snapshots.front()), *endB.Document);
        placements.Add(std::move(apertureCopies[0].Snapshots.front()), *endA.Document);
    }
    return placements.Command();
}

std::unique_ptr<ICommand> MakeDeleteLinkPairCommand(WorldDocument& world, PersistentEntityId link,
                                                    SelectionService& selection)
{
    const std::optional<FoundLink> found = FindWorldLink(world, link);
    if (!found.has_value())
        return nullptr;
    const LinkEnd endA = OpenLinkEnd(world, found->Value.ZoneA, found->Value.EndpointA.Target);
    const LinkEnd endB = OpenLinkEnd(world, found->Value.ZoneB, found->Value.EndpointB.Target);

    // One delete per document, so a document holding the link and both its
    // apertures loses all three in one command.
    struct DocumentDeletes
    {
        EditorDocument* Document = nullptr;
        std::vector<EntityId> Entities;
    };
    std::vector<DocumentDeletes> deletes;
    const auto remove = [&](EditorDocument& document, EntityId entity) {
        auto held = std::ranges::find(deletes, &document, &DocumentDeletes::Document);
        if (held == deletes.end())
            held = deletes.insert(deletes.end(), DocumentDeletes{ &document, {} });
        if (std::ranges::find(held->Entities, entity) == held->Entities.end())
            held->Entities.push_back(entity);
    };
    remove(world.LinkHostDocument(), found->Entity);
    for (const LinkEnd& end : { endA, endB })
        if (end.Loaded())
            remove(*end.Document, end.Entity);

    std::vector<std::unique_ptr<ICommand>> commands;
    for (DocumentDeletes& document : deletes)
        commands.push_back(MakeDeleteEntitiesCommand(document.Entities, document.Document->GetScene(),
                                                     *document.Document, selection));
    return Composite(std::move(commands));
}

std::unique_ptr<ICommand> MakeLinkZonesFollowCommand(WorldDocument& world, std::span<const PersistentEntityId> moved,
                                                     ZoneId target)
{
    std::vector<PersistentEntityId> links;
    for (const PersistentEntityId aperture : moved)
        for (const ApertureClaim& claim : world.ApertureClaims(aperture))
            if (std::ranges::find(links, claim.Link) == links.end())
                links.push_back(claim.Link);

    std::vector<std::unique_ptr<ICommand>> commands;
    for (const PersistentEntityId link : links)
    {
        const std::optional<FoundLink> found = FindWorldLink(world, link);
        if (!found.has_value())
            continue;
        WorldLink after = found->Value;
        for (const PersistentEntityId aperture : moved)
        {
            if (after.EndpointA.Target == aperture)
                after.ZoneA = target;
            if (after.EndpointB.Target == aperture)
                after.ZoneB = target;
        }
        commands.push_back(MakeSetWorldLinkCommand(world, link, found->Value, after));
    }
    if (commands.empty())
        return nullptr;
    return commands.size() == 1 ? std::move(commands.front()) : Composite(std::move(commands));
}
