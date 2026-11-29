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
    if (world.IsWorld() && zone.IsValid() && !world.IsZoneOpen(zone))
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
    if (!world.IsWorld())
        return std::nullopt;
    const EditorScene& scene = world.WorldSceneDocument().GetScene();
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

// Copies of `entities`, all of one document, each alone and under its own
// identity, named together as a duplicate's copies are.
std::vector<EntitySnapshot> CopiesUnder(const EditorDocument& document, std::span<const EntityId> entities,
                                        std::span<const PersistentEntityId> identities, const SnapshotRemap& remap = {})
{
    BranchCopy copy = CaptureBranchCopy(document, entities, DuplicateBranchPolicy::EntityOnly,
                                        [&](std::vector<EntitySnapshot>& snapshots) {
                                            if (remap)
                                                remap(snapshots);
                                            for (std::size_t i = 0; i < snapshots.size(); ++i)
                                                SetSnapshotIdentity(snapshots[i], identities[i]);
                                        });
    return std::move(copy.Snapshots);
}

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
    if (!world.IsWorld())
        return {};
    EditorDocument* documentA = world.ZoneDocument(a.Zone);
    EditorDocument* documentB = world.ZoneDocument(b.Zone);
    if (documentA == nullptr || documentB == nullptr)
        return {};
    EditorDocument& worldScene = world.WorldSceneDocument();

    PlacedLink placed{ .Command = nullptr,
                       .Link = worldScene.GetScene().MintPersistentId(),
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

    std::vector<std::unique_ptr<ICommand>> commands;
    commands.push_back(std::make_unique<PlaceEntityCommand>(
        LinkApertureSnapshot(world, a.Frame, a.HalfExtents, placed.ApertureA, nameA), *documentA, nullptr));
    commands.push_back(std::make_unique<PlaceEntityCommand>(
        LinkApertureSnapshot(world, b.Frame, b.HalfExtents, placed.ApertureB, nameB), *documentB, nullptr));
    commands.push_back(std::make_unique<PlaceEntityCommand>(
        WorldLinkSnapshot(world, link, placed.Link, worldScene.GetScene().NextEntityName(kLinkName)), worldScene,
        selection));
    placed.Command = Composite(std::move(commands));
    return placed;
}

std::unique_ptr<ICommand> MakeSetWorldLinkCommand(WorldDocument& world, PersistentEntityId link, WorldLink before,
                                                  WorldLink after)
{
    if (!world.IsWorld())
        return nullptr;
    EditorDocument& worldScene = world.WorldSceneDocument();
    return std::make_unique<ValueCommand<WorldLink>>(
        std::move(before), std::move(after),
        [&scene = worldScene.GetScene(), link](const WorldLink& value) {
            scene.SetComponent(scene.EntityWithPersistentId(link), value);
        },
        worldScene);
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

    const std::vector<ApertureClaim> claims = ClaimsOn(world, aperture);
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
        // Validation and the other end read world transforms next.
        scene.RefreshDerivedTransforms();
    }
}

std::unique_ptr<ICommand> MakeSetAperturesCommand(std::vector<ApertureEdit> edits)
{
    if (edits.empty())
        return nullptr;
    return std::make_unique<SetAperturesCommand>(std::move(edits));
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

    EditorDocument& worldScene = world.WorldSceneDocument();
    const CopiedIdentity copyA{ found->Value.EndpointA.Target, endA.Document->GetScene().MintPersistentId() };
    const CopiedIdentity copyB{ found->Value.EndpointB.Target, endB.Document->GetScene().MintPersistentId() };
    const std::array copied{ copyA, copyB };
    std::vector<EntitySnapshot> linkCopy =
        CopiesUnder(worldScene, std::span(&found->Entity, 1),
                    std::array{ worldScene.GetScene().MintPersistentId() },
                    [&world, &copied](std::vector<EntitySnapshot>& snapshots) {
                        RemapWorldConnectionDuplicateSnapshots(world, snapshots, copied);
                    });
    std::vector<EntitySnapshot> apertureCopies;
    if (endA.Document == endB.Document)
        apertureCopies = CopiesUnder(*endA.Document, std::array{ endA.Entity, endB.Entity },
                                     std::array{ copyA.Copy, copyB.Copy });
    else
    {
        apertureCopies = CopiesUnder(*endA.Document, std::span(&endA.Entity, 1), std::array{ copyA.Copy });
        apertureCopies.push_back(
            std::move(CopiesUnder(*endB.Document, std::span(&endB.Entity, 1), std::array{ copyB.Copy }).front()));
    }

    // The copy the selection takes is placed last, so nothing placed after it
    // can be selected in a document the selection does not address.
    EditorDocument& focus = world.FocusDocument();
    const bool selectA = endA.Document == &focus;
    const bool selectB = !selectA && endB.Document == &focus;
    std::vector<std::unique_ptr<ICommand>> commands;
    commands.push_back(std::make_unique<PlaceEntityCommand>(std::move(linkCopy.front()), worldScene,
                                                            &worldScene == &focus ? &selection : nullptr));
    commands.push_back(std::make_unique<PlaceEntityCommand>(std::move(apertureCopies[1]), *endB.Document,
                                                            selectB ? &selection : nullptr));
    commands.push_back(std::make_unique<PlaceEntityCommand>(std::move(apertureCopies[0]), *endA.Document,
                                                            selectA ? &selection : nullptr));
    return Composite(std::move(commands));
}

std::unique_ptr<ICommand> MakeDeleteLinkPairCommand(WorldDocument& world, PersistentEntityId link,
                                                    SelectionService& selection)
{
    const std::optional<FoundLink> found = FindWorldLink(world, link);
    if (!found.has_value())
        return nullptr;
    EditorDocument& worldScene = world.WorldSceneDocument();
    std::vector<std::unique_ptr<ICommand>> commands;
    commands.push_back(std::make_unique<SelectCommand>(selection, SelectableRef{}));
    commands.push_back(std::make_unique<DeleteEntityCommand>(found->Entity, worldScene.GetScene(), worldScene));
    const LinkEnd endA = OpenLinkEnd(world, found->Value.ZoneA, found->Value.EndpointA.Target);
    const LinkEnd endB = OpenLinkEnd(world, found->Value.ZoneB, found->Value.EndpointB.Target);
    if (endA.Loaded())
        commands.push_back(std::make_unique<DeleteEntityCommand>(endA.Entity, endA.Document->GetScene(), *endA.Document));
    if (endB.Loaded() && (endB.Document != endA.Document || endB.Entity != endA.Entity))
        commands.push_back(std::make_unique<DeleteEntityCommand>(endB.Entity, endB.Document->GetScene(), *endB.Document));
    return Composite(std::move(commands));
}

std::unique_ptr<ICommand> MakeLinkZonesFollowCommand(WorldDocument& world, std::span<const PersistentEntityId> moved,
                                                     ZoneId target)
{
    std::vector<std::unique_ptr<ICommand>> commands;
    if (!world.IsWorld())
        return nullptr;
    const EditorScene& scene = world.WorldSceneDocument().GetScene();
    const World& components = scene.GetRegistry().Components;
    for (const EntityId entity : scene.GetAllEntities())
    {
        const WorldLink* link = components.TryGet<WorldLink>(entity);
        if (link == nullptr)
            continue;
        WorldLink after = *link;
        for (const PersistentEntityId aperture : moved)
        {
            if (link->EndpointA.Target == aperture)
                after.ZoneA = target;
            if (link->EndpointB.Target == aperture)
                after.ZoneB = target;
        }
        if (after.ZoneA != link->ZoneA || after.ZoneB != link->ZoneB)
            commands.push_back(MakeSetWorldLinkCommand(world, scene.PersistentIdOf(entity), *link, after));
    }
    if (commands.empty())
        return nullptr;
    return commands.size() == 1 ? std::move(commands.front()) : Composite(std::move(commands));
}
