#include "LinkEditorAdapters.h"

#include "EditorTheme.h"
#include "authoring/AffordanceStrokes.h"
#include "authoring/EntityReferences.h"
#include "authoring/WorldConnectionRows.h"
#include "commands/CommandStack.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/LinkAuthoring.h"
#include "document/SpaceComponents.h"
#include "document/WorldDocument.h"
#include "document/commands/LinkPairCommands.h"
#include "properties/SettingProperties.h"
#include "selection/SelectionService.h"

#include <core/text/ValueText.h>
#include <zone/WorldConnectionComponents.h>
#include <zone/WorldPartitionManifest.h>

#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <unordered_set>

namespace
{
constexpr std::string_view kDuplicatePair = "duplicate_pair";
constexpr std::string_view kDeletePair = "delete_pair";
constexpr std::string_view kEndA = "endpoint_a";
constexpr std::string_view kEndB = "endpoint_b";
constexpr std::string_view kLinkTo = "link_to";
constexpr float kSmallestHalfExtent = 0.025f;
// Metres the front arrow reaches out of an aperture.
constexpr float kFrontArrow = 1.0f;
constexpr float kLabelClearance = 0.35f;

ApertureState ShownAs(LinkState state)
{
    switch (state)
    {
    case LinkState::Linked: return ApertureState::Linked;
    case LinkState::NotUpright: return ApertureState::NotUpright;
    case LinkState::DemandOnly: return ApertureState::Unlinked;
    case LinkState::Invalid: return ApertureState::Invalid;
    }
    return ApertureState::Invalid;
}

Vec4 StrokeColour(ApertureState state, bool selected)
{
    if (state == ApertureState::Invalid)
        return EditorTheme::ProblemError;
    if (selected)
        return EditorTheme::Selection;
    switch (state)
    {
    case ApertureState::Linked: return EditorTheme::ZoneGraphLink;
    case ApertureState::NotUpright: return EditorTheme::ProblemWarning;
    case ApertureState::Unlinked:
    case ApertureState::Invalid: break;
    }
    return EditorTheme::BoundsBox;
}

std::string_view StateText(ApertureState state)
{
    switch (state)
    {
    case ApertureState::Linked: return "Linked";
    case ApertureState::NotUpright: return "Not upright";
    case ApertureState::Unlinked: return "Unlinked";
    case ApertureState::Invalid: break;
    }
    return "Invalid link";
}

std::string StateSentence(ApertureState state)
{
    switch (state)
    {
    case ApertureState::Linked: return "Linked: what enters the front comes out of the other end";
    case ApertureState::NotUpright: return "Linked, but not upright: characters cannot pass";
    case ApertureState::Unlinked: return "Unlinked: no link names this aperture";
    case ApertureState::Invalid: break;
    }
    return "Invalid: see the problems below";
}

// The rectangle with a faint fill, and an arrow out of its front.
void AppendAperture(ViewportAffordanceOutput& output, const Transform3f& frame, Vec2d halfExtents, Vec4 colour,
                    float fill)
{
    const Vec3d origin = frame.Position;
    const Vec3d right = frame.Right() * halfExtents.X;
    const Vec3d up = frame.Up() * halfExtents.Y;
    const Vec3d corners[4] = { origin - right - up, origin + right - up, origin + right + up, origin - right + up };
    for (int i = 0; i < 4; ++i)
        AppendLine(output, corners[i], corners[(i + 1) % 4], colour, 2.0f);
    if (fill > 0.0f)
        AppendQuad(output, corners[0], corners[1], corners[2], corners[3], Vec4{ colour.X, colour.Y, colour.Z, fill });
    const Vec3d front = frame.Forward();
    AppendArrow(output, origin + front * 0.05f, origin + front * kFrontArrow, frame.Right(), colour);
}

float FillFor(bool selected)
{
    return selected ? 0.20f : 0.10f;
}

std::optional<std::pair<Transform3f, Vec2d>> ApertureAt(const LinkEnd& end)
{
    if (!end.Loaded())
        return std::nullopt;
    const EditorScene& scene = end.Document->GetScene();
    const Transform3f* frame = scene.TryGetWorldTransform(end.Entity);
    const LinkAperture* aperture = scene.GetRegistry().Components.TryGet<LinkAperture>(end.Entity);
    if (frame == nullptr || aperture == nullptr)
        return std::nullopt;
    return std::pair{ *frame, aperture->HalfExtents };
}

std::string IdentityText(PersistentEntityId id)
{
    return id.IsValid() ? PersistentEntityIdToString(id) : std::string{};
}

// A reference shown and followed, never set here.
PropertyNode ReadOnlyReference(std::string key, std::string label, PersistentEntityId target, std::string none,
                               std::string tooltip)
{
    PropertyNode node =
        EntityReferenceProperty(std::move(key), std::move(label), IdentityText(target), std::move(none),
                                std::move(tooltip));
    node.Descriptor.ReadOnly = true;
    node.Descriptor.Verbs.clear();
    return node;
}

std::vector<PropertyVerb> PairVerbs()
{
    return { { .Id = std::string(kDuplicatePair), .Label = "Duplicate Pair" },
             { .Id = std::string(kDeletePair), .Label = "Delete Pair", .Removes = true } };
}

PropertyEditResult Run(CommandStack& commands, std::unique_ptr<ICommand> command)
{
    if (command == nullptr)
        return PropertyEditResult::Refused;
    commands.Execute(std::move(command));
    return PropertyEditResult::Applied;
}

PropertyEditResult ActOnPair(EditorComponentInspectorContext& context, PersistentEntityId link, std::string_view verb)
{
    if (verb == kDuplicatePair)
        return Run(context.Commands, MakeDuplicateLinkPairCommand(context.World, link, context.Selection));
    if (verb == kDeletePair)
        return Run(context.Commands, MakeDeleteLinkPairCommand(context.World, link, context.Selection));
    return PropertyEditResult::Gone;
}

class ApertureResizeTransaction final : public IValueEditTransaction<RectangleEditValue>
{
public:
    ApertureResizeTransaction(CommandStack& commands, std::vector<ApertureEdit> base)
        : Commands(commands)
        , Base(std::move(base))
    {
    }

    void Preview(const RectangleEditValue& value) override { ApplyApertureEdits(Resized(value), true); }

    void Commit(const RectangleEditValue& value) override
    {
        ApplyApertureEdits(Base, false);
        if (std::unique_ptr<ICommand> command = MakeSetAperturesCommand(Resized(value)))
            Commands.Execute(std::move(command));
    }

    void Cancel() override { ApplyApertureEdits(Base, false); }

private:
    [[nodiscard]] std::vector<ApertureEdit> Resized(const RectangleEditValue& value) const
    {
        std::vector<ApertureEdit> edits = Base;
        ResizeLinkedApertures(edits, value.CenterOffset, value.HalfExtents);
        return edits;
    }

    CommandStack& Commands;
    std::vector<ApertureEdit> Base;
};

class LinkApertureEditorAdapter final : public IEditorComponentAdapter
{
public:
    ComponentTypeId Type() const override { return ResolveComponentTypeId<LinkAperture>(); }
    bool AllowEntityScale() const override { return false; }
    bool AuthorsViewportAffordances() const override { return true; }

    void BuildViewport(const EditorComponentContext& context, ViewportAffordanceOutput& output) const override
    {
        const LinkAperture* aperture = context.Scene.GetRegistry().Components.TryGet<LinkAperture>(context.Entity);
        if (aperture == nullptr)
            return;
        const PersistentEntityId id = context.Scene.PersistentIdOf(context.Entity);
        const std::vector<ApertureClaim> claims = ClaimsOn(context.World, id);
        const ApertureState state = StateOfAperture(claims, context.World.ValidationRecords());
        const Vec4 colour = StrokeColour(state, context.Selected);
        AppendAperture(output, context.Transform, aperture->HalfExtents, colour, FillFor(context.Selected));

        std::string label(StateText(state));
        if (claims.size() == 1)
        {
            const ApertureClaim& claim = claims.front();
            label += " to " + ZoneDisplayName(context.World.Manifest(), claim.PartnerZone());
            const LinkEnd partner = FindLinkEnd(context.World, claim.PartnerZone(), claim.Partner());
            const bool itself = partner.Document == &context.Document && partner.Entity == context.Entity;
            if (const auto other = ApertureAt(partner); other.has_value() && !itself)
            {
                AppendLine(output, context.Transform.Position, other->first.Position, colour);
                // An aperture in the focused document draws itself.
                if (partner.Document != &context.Document)
                    AppendAperture(output, other->first, other->second, colour, 0.0f);
            }
        }
        output.Labels.push_back(
            { context.Transform.Position + context.Transform.Up() * (aperture->HalfExtents.Y + kLabelClearance),
              colour, std::move(label) });
        output.PickProxies.push_back({ .Shape = EditorPickProxy::Kind::Rectangle,
                                       .Entity = context.Entity,
                                       .LocalToWorld = context.Transform,
                                       .HalfExtents = aperture->HalfExtents });
        if (!context.Selected)
            return;
        output.Rectangles.push_back(RectEditTarget{
            .Key = (id.Value << 2) | 2u,
            .LocalToWorld = context.Transform,
            .HalfExtents = aperture->HalfExtents,
            .BeginEdit =
                [&world = context.World, &document = context.Document, &commands = context.Commands, id] {
                    return std::make_unique<ApertureResizeTransaction>(commands,
                                                                       LinkedApertures(world, document, id));
                },
        });
    }

    bool AuthorsInspectorRows() const override { return true; }

    std::vector<PropertyNode> InspectorNodes(const EditorComponentInspectorContext& context) const override
    {
        const LinkAperture* aperture =
            std::as_const(context.Scene.GetRegistry()).Components.TryGet<LinkAperture>(context.Entity);
        if (aperture == nullptr)
            return {};
        const PersistentEntityId id = context.Scene.PersistentIdOf(context.Entity);
        const std::vector<ApertureClaim> claims = ClaimsOn(context.World, id);
        const std::span<const ContentRiskRecord> records = context.World.ValidationRecords();

        PropertyNode group = GroupProperty("aperture", "Aperture");
        if (claims.size() == 1)
            group.Descriptor.Verbs = PairVerbs();
        const std::array<double, 2> half{ aperture->HalfExtents.X, aperture->HalfExtents.Y };
        group.Children.push_back(VectorProperty(
            "half_extents", "Half Extents", half,
            "Half the opening's width and height, in metres. The aperture at the other end resizes with it."));
        group.Children.push_back(ReadOnlyReference("linked_to", "Linked To",
                                                   claims.empty() ? PersistentEntityId{}
                                                                  : context.World.WorldSceneDocument()
                                                                        .GetScene()
                                                                        .PersistentIdOf(claims.front().Link),
                                                   "No link", "The link in the world scene that names this aperture."));
        if (claims.size() == 1)
        {
            PropertyNode other = ReadOnlyReference("other_end", "Other End", claims.front().Partner(), "None",
                                                   "The aperture what enters this one comes out of.");
            ShowEntityReference(other,
                                ReadEntityReference(context.World, other.Value, claims.front().PartnerZone()));
            group.Children.push_back(std::move(other));
        }
        group.Children.push_back(NoteProperty("state", "State", StateSentence(StateOfAperture(claims, records))));
        if (claims.size() > 1)
            group.Children.push_back(
                NoteProperty("claims", "Named By", std::to_string(claims.size()) + " links; one end has one link"));
        if (claims.size() == 1)
            AppendValidationNotes(group.Children, records, ContentRiskSourceKind::Link, claims.front().Value.Id.Value,
                                  "The link is valid");
        else if (claims.empty())
            AppendValidationNotes(group.Children, records, ContentRiskSourceKind::Entity, id.Value,
                                  "Nothing names it yet");
        return { std::move(group) };
    }

    PropertyEditResult SetInspectorValue(EditorComponentInspectorContext& context, std::string_view key,
                                         std::string_view value) const override
    {
        const LinkAperture* aperture =
            std::as_const(context.Scene.GetRegistry()).Components.TryGet<LinkAperture>(context.Entity);
        if (aperture == nullptr)
            return PropertyEditResult::Gone;
        if (key != "half_extents")
            return PropertyEditResult::Gone;
        const std::optional<std::vector<double>> half = ParseVector(value, 2);
        if (!half.has_value())
            return PropertyEditResult::Refused;
        const Vec2d sized{ std::max(kSmallestHalfExtent, static_cast<float>((*half)[0])),
                           std::max(kSmallestHalfExtent, static_cast<float>((*half)[1])) };
        if (sized == aperture->HalfExtents)
            return PropertyEditResult::Unchanged;
        std::vector<ApertureEdit> edits =
            LinkedApertures(context.World, context.Document, context.Scene.PersistentIdOf(context.Entity));
        ResizeLinkedApertures(edits, Vec2d{ 0.0f, 0.0f }, sized);
        return Run(context.Commands, MakeSetAperturesCommand(std::move(edits)));
    }

    PropertyEditResult ActInspector(EditorComponentInspectorContext& context, std::string_view key,
                                    std::string_view verb, std::string_view) const override
    {
        if (key != "aperture")
            return PropertyEditResult::Gone;
        const std::vector<ApertureClaim> claims = ClaimsOn(context.World, context.Scene.PersistentIdOf(context.Entity));
        if (claims.size() != 1)
            return PropertyEditResult::Refused;
        const PersistentEntityId link = context.World.WorldSceneDocument().GetScene().PersistentIdOf(claims.front().Link);
        return ActOnPair(context, link, verb);
    }
};

class WorldLinkEditorAdapter final : public IEditorComponentAdapter
{
public:
    ComponentTypeId Type() const override { return ResolveComponentTypeId<WorldLink>(); }
    bool AuthorsViewportAffordances() const override { return true; }

    // Both apertures with the world scene focused, each picking the link.
    void BuildViewport(const EditorComponentContext& context, ViewportAffordanceOutput& output) const override
    {
        const WorldLink* link = context.Scene.GetRegistry().Components.TryGet<WorldLink>(context.Entity);
        if (link == nullptr || !context.World.IsWorld())
            return;
        const Vec4 colour =
            StrokeColour(ShownAs(StateOfLink(*link, context.World.ValidationRecords())), context.Selected);
        std::optional<Vec3d> centres[2];
        const std::array ends{ std::pair{ link->ZoneA, link->EndpointA.Target },
                               std::pair{ link->ZoneB, link->EndpointB.Target } };
        for (std::size_t side = 0; side < ends.size(); ++side)
        {
            const auto aperture = ApertureAt(FindLinkEnd(context.World, ends[side].first, ends[side].second));
            if (!aperture.has_value())
                continue;
            const auto& [frame, halfExtents] = *aperture;
            AppendAperture(output, frame, halfExtents, colour, FillFor(context.Selected));
            output.Labels.push_back({ frame.Position + frame.Up() * (halfExtents.Y + kLabelClearance), colour,
                                      std::string(side == 0 ? "A \xC2\xB7 " : "B \xC2\xB7 ")
                                          + ZoneDisplayName(context.World.Manifest(), ends[side].first) });
            output.PickProxies.push_back({ .Shape = EditorPickProxy::Kind::Rectangle,
                                           .Entity = context.Entity,
                                           .LocalToWorld = frame,
                                           .HalfExtents = halfExtents });
            centres[side] = frame.Position;
        }
        if (centres[0].has_value() && centres[1].has_value())
            AppendLine(output, *centres[0], *centres[1], colour);
    }

    bool AuthorsInspectorRows() const override { return true; }

    std::vector<PropertyNode> InspectorNodes(const EditorComponentInspectorContext& context) const override
    {
        const WorldLink* link = std::as_const(context.Scene.GetRegistry()).Components.TryGet<WorldLink>(context.Entity);
        if (link == nullptr || !context.World.IsWorld())
            return {};
        const WorldPartitionManifest& manifest = context.World.Manifest();
        const bool spatial = link->EndpointA.Target.IsValid() || link->EndpointB.Target.IsValid();

        PropertyNode group = GroupProperty("link", "Link");
        group.Descriptor.Verbs.push_back({ .Id = "swap", .Label = "Swap Ends" });
        if (spatial)
            for (PropertyVerb& verb : PairVerbs())
                group.Descriptor.Verbs.push_back(std::move(verb));

        PropertyNode id = NoteProperty("id", "Id", LinkIdToString(link->Id));
        id.Descriptor.Verbs.push_back({ .Id = "generate", .Label = "Generate" });
        group.Children.push_back(std::move(id));
        group.Children.push_back(DirectionsRow(link->Directions));
        group.Children.push_back(EndRow(context, kEndA, "End A", link->EndpointA.Target, link->ZoneA));
        group.Children.push_back(EndRow(context, kEndB, "End B", link->EndpointB.Target, link->ZoneB));
        if (spatial)
        {
            group.Children.push_back(NoteProperty("zone_a", "Zone A", ZoneDisplayName(manifest, link->ZoneA)));
            group.Children.push_back(NoteProperty("zone_b", "Zone B", ZoneDisplayName(manifest, link->ZoneB)));
        }
        else
        {
            group.Children.push_back(ZoneChoiceRow("zone_a", "Zone A", manifest, link->ZoneA));
            group.Children.push_back(ZoneChoiceRow("zone_b", "Zone B", manifest, link->ZoneB));
        }
        const LinkState state = StateOfLink(*link, context.World.ValidationRecords());
        group.Children.push_back(NoteProperty("state", "State",
                                              state == LinkState::DemandOnly
                                                  ? std::string("Demand only: zone B streams in beside zone A")
                                                  : StateSentence(ShownAs(state))));
        AppendValidationNotes(group.Children, context.World.ValidationRecords(), ContentRiskSourceKind::Link,
                              link->Id.Value, "Identity, zones and ends are valid");
        return { std::move(group) };
    }

    std::optional<EntityReferenceFilter> ReferenceFilter(const EditorComponentInspectorContext& context,
                                                         std::string_view key) const override
    {
        const WorldLink* link = std::as_const(context.Scene.GetRegistry()).Components.TryGet<WorldLink>(context.Entity);
        if (link == nullptr || !context.World.IsWorld() || (key != kEndA && key != kEndB))
            return std::nullopt;
        return Unclaimed(context.World, key == kEndA ? link->EndpointA.Target : link->EndpointB.Target);
    }

    PropertyEditResult SetInspectorValue(EditorComponentInspectorContext& context, std::string_view key,
                                         std::string_view value) const override
    {
        const WorldLink* link = std::as_const(context.Scene.GetRegistry()).Components.TryGet<WorldLink>(context.Entity);
        if (link == nullptr || !context.World.IsWorld())
            return PropertyEditResult::Gone;
        WorldLink after = *link;
        if (key == kEndA || key == kEndB)
        {
            PersistableRef& end = key == kEndA ? after.EndpointA : after.EndpointB;
            const PersistentEntityId current = end.Target;
            end = {};
            if (!value.empty())
            {
                const std::optional<PersistentEntityId> target = PersistentEntityIdFromString(value);
                const std::optional<EntityReferenceSubject> aperture =
                    target.has_value() ? AdmittedEntityReference(context.World, Unclaimed(context.World, current), *target)
                                       : std::nullopt;
                const ZoneId zone = aperture.has_value() ? ZoneHolding(context.World, aperture->Document) : ZoneId{};
                if (!zone.IsValid())
                    return PropertyEditResult::Refused;
                end.Target = *target;
                (key == kEndA ? after.ZoneA : after.ZoneB) = zone;
            }
        }
        else if (key == "directions")
        {
            const std::optional<std::uint32_t> directions = ParseDirections(value);
            if (!directions.has_value())
                return PropertyEditResult::Refused;
            after.Directions = *directions;
        }
        else if (key == "zone_a" || key == "zone_b")
        {
            const std::optional<ZoneId> zone = ZoneDisplayedAs(context.World.Manifest(), value);
            if (!zone.has_value())
                return PropertyEditResult::Refused;
            (key == "zone_a" ? after.ZoneA : after.ZoneB) = *zone;
        }
        else
            return PropertyEditResult::Gone;
        return Commit(context, *link, after);
    }

    PropertyEditResult ActInspector(EditorComponentInspectorContext& context, std::string_view key,
                                    std::string_view verb, std::string_view) const override
    {
        const WorldLink* link = std::as_const(context.Scene.GetRegistry()).Components.TryGet<WorldLink>(context.Entity);
        if (link == nullptr || !context.World.IsWorld())
            return PropertyEditResult::Gone;
        WorldLink after = *link;
        if (key == "id" && verb == "generate")
            after.Id = context.World.MintLinkId();
        else if (key == "link" && verb == "swap")
            SwapWorldLinkEnds(after);
        else if (key == "link")
            return ActOnPair(context, context.Scene.PersistentIdOf(context.Entity), verb);
        else
            return PropertyEditResult::Gone;
        return Commit(context, *link, after);
    }

private:
    // Apertures in a zone that no link names, and the end's own aperture, so
    // picking it again is not refused.
    static EntityReferenceFilter Unclaimed(WorldDocument& world, PersistentEntityId current)
    {
        std::unordered_set<std::uint64_t> claimed;
        const EditorScene& scene = world.WorldSceneDocument().GetScene();
        for (const EntityId entity : scene.GetAllEntities())
            if (const WorldLink* link = scene.GetRegistry().Components.TryGet<WorldLink>(entity))
            {
                claimed.insert(link->EndpointA.Target.Value);
                claimed.insert(link->EndpointB.Target.Value);
            }
        return EntityReferenceFilter{
            .Within = nullptr,
            .Admits = [&world, claimed = std::move(claimed), current](const EntityReferenceSubject& subject) {
                if (&subject.Document == &world.WorldSceneDocument()
                    || !subject.Components.HasComponent<LinkAperture>(subject.Entity))
                    return false;
                const PersistentEntityId id = subject.Document.GetScene().PersistentIdOf(subject.Entity);
                return id == current || !claimed.contains(id.Value);
            },
        };
    }

    static PropertyNode EndRow(const EditorComponentInspectorContext& context, std::string_view key,
                               std::string label, PersistentEntityId target, ZoneId zone)
    {
        PropertyNode node =
            EntityReferenceProperty(std::string(key), std::move(label), IdentityText(target), "None",
                                    "An aperture no other link names, in any open zone. The link's zone for this end "
                                    "follows it.");
        if (target.IsValid())
            ShowEntityReference(node, ReadEntityReference(context.World, node.Value, zone));
        return node;
    }

    static PropertyEditResult Commit(EditorComponentInspectorContext& context, const WorldLink& before,
                                     const WorldLink& after)
    {
        return Run(context.Commands, MakeSetWorldLinkCommand(context.World, context.Scene.PersistentIdOf(context.Entity),
                                                             before, after));
    }
};

class OpeningLinkEditorAdapter final : public IEditorComponentAdapter
{
public:
    ComponentTypeId Type() const override { return ResolveComponentTypeId<Opening>(); }
    bool AuthorsInspectorRows() const override { return true; }
    bool InspectorRowsFollowFields() const override { return true; }

    std::vector<PropertyNode> InspectorNodes(const EditorComponentInspectorContext& context) const override
    {
        if (!context.World.IsWorld() || !ZoneHolding(context.World, context.Document).IsValid())
            return {};
        return { EntityReferenceProperty(std::string(kLinkTo), "Link To Opening", {}, "Choose an opening",
                                         "Joins this opening to another in any open zone with a world link: an "
                                         "aperture stands in each, and the link is selected in the world scene.") };
    }

    std::optional<EntityReferenceFilter> ReferenceFilter(const EditorComponentInspectorContext& context,
                                                         std::string_view key) const override
    {
        if (key != kLinkTo || !context.World.IsWorld())
            return std::nullopt;
        return OtherOpenings(context);
    }

    PropertyEditResult SetInspectorValue(EditorComponentInspectorContext& context, std::string_view key,
                                         std::string_view value) const override
    {
        if (key != kLinkTo)
            return PropertyEditResult::Gone;
        const std::optional<PersistentEntityId> target = PersistentEntityIdFromString(value);
        const std::optional<EntityReferenceSubject> other =
            target.has_value() ? AdmittedEntityReference(context.World, OtherOpenings(context), *target) : std::nullopt;
        if (!other.has_value())
            return PropertyEditResult::Refused;
        const std::optional<OpeningShape> from = ShapeOf(context.Document, context.Entity);
        const std::optional<OpeningShape> to = ShapeOf(other->Document, other->Entity);
        const ZoneId fromZone = ZoneHolding(context.World, context.Document);
        const ZoneId toZone = ZoneHolding(context.World, other->Document);
        if (!from.has_value() || !to.has_value() || !fromZone.IsValid() || !toZone.IsValid())
            return PropertyEditResult::Refused;

        const std::array<ApertureFit, 2> fits = FitLinkToOpenings(*from, *to);
        // Focusing clears the undo history, so it comes first and the link is
        // the step undo takes back.
        if (!context.World.FocusWorldScene())
            return PropertyEditResult::Refused;
        PlacedLink placed = MakePlaceLinkCommand(context.World, { fromZone, fits[0].Frame, fits[0].HalfExtents },
                                                 { toZone, fits[1].Frame, fits[1].HalfExtents }, DockDirectionBoth,
                                                 &context.Selection);
        return Run(context.Commands, std::move(placed.Command));
    }

private:
    static EntityReferenceFilter OtherOpenings(const EditorComponentInspectorContext& context)
    {
        return EntityReferenceFilter{
            .Within = nullptr,
            .Admits = [&self = context.Document, entity = context.Entity](const EntityReferenceSubject& subject) {
                return subject.Components.HasComponent<Opening>(subject.Entity)
                    && (&subject.Document != &self || subject.Entity != entity);
            },
        };
    }

    static std::optional<OpeningShape> ShapeOf(const EditorDocument& document, EntityId entity)
    {
        const EditorScene& scene = document.GetScene();
        const Opening* opening = scene.GetRegistry().Components.TryGet<Opening>(entity);
        const Transform3f* frame = scene.TryGetWorldTransform(entity);
        if (opening == nullptr || frame == nullptr)
            return std::nullopt;
        return OpeningShape{ *frame, opening->Width, opening->Height };
    }
};
} // namespace

std::unique_ptr<IEditorComponentAdapter> MakeLinkApertureEditorAdapter()
{
    return std::make_unique<LinkApertureEditorAdapter>();
}

std::unique_ptr<IEditorComponentAdapter> MakeWorldLinkEditorAdapter()
{
    return std::make_unique<WorldLinkEditorAdapter>();
}

std::unique_ptr<IEditorComponentAdapter> MakeOpeningLinkEditorAdapter()
{
    return std::make_unique<OpeningLinkEditorAdapter>();
}
