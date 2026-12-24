#include "LinkEditorAdapters.h"

#include "EditorTheme.h"
#include "authoring/AffordanceStrokes.h"
#include "authoring/EntityReferences.h"
#include "authoring/RuntimeFieldText.h"
#include "authoring/WorldConnectionRows.h"
#include "commands/CommandStack.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/LinkAuthoring.h"
#include "document/LinkCook.h"
#include "document/WorldDocument.h"
#include "document/commands/LinkPairCommands.h"
#include "properties/SettingProperties.h"
#include "selection/SelectionService.h"

#include <core/metadata/RuntimeSchema.h>
#include <core/text/ValueText.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <zone/WorldConnectionComponents.h>
#include <zone/WorldPartitionManifest.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace
{
constexpr std::string_view kDuplicatePair = "duplicate_pair";
constexpr std::string_view kDeletePair = "delete_pair";
constexpr std::string_view kQuarterTurn = "quarter_turn";
constexpr std::string_view kEndA = "endpoint_a";
constexpr std::string_view kEndB = "endpoint_b";
constexpr std::string_view kCarriesLiveLight = "carries_live_light";
constexpr std::string_view kMinimumExitRise = "minimum_exit_rise";
constexpr std::string_view kGravity = "gravity";
constexpr float kSmallestHalfExtent = 0.025f;
// Metres the front arrow reaches out of an aperture.
constexpr float kFrontArrow = 1.0f;
constexpr float kLabelClearance = 0.35f;

ApertureState ShownAs(AuthoredLinkState state)
{
    switch (state)
    {
    case AuthoredLinkState::Linked: return ApertureState::Linked;
    case AuthoredLinkState::DemandOnly: return ApertureState::Unlinked;
    case AuthoredLinkState::Invalid: return ApertureState::Invalid;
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
        const std::span<const ApertureClaim> claims = context.World.ApertureClaims(id);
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
        const std::span<const ApertureClaim> claims = context.World.ApertureClaims(id);
        const std::span<const ContentRiskRecord> records = context.World.ValidationRecords();

        PropertyNode group = GroupProperty("aperture", "Aperture");
        group.Descriptor.Verbs.push_back({ .Id = std::string(kQuarterTurn), .Label = "Turn 90\xC2\xB0" });
        if (claims.size() == 1)
            for (PropertyVerb& verb : PairVerbs())
                group.Descriptor.Verbs.push_back(std::move(verb));
        const std::array<double, 2> half{ aperture->HalfExtents.X, aperture->HalfExtents.Y };
        group.Children.push_back(VectorProperty(
            "half_extents", "Half Extents", half,
            "Half the aperture's width and height, in metres. The aperture at the other end resizes with it."));
        group.Children.push_back(ReadOnlyReference("linked_to", "Linked To",
                                                   claims.empty() ? PersistentEntityId{} : claims.front().Link,
                                                   "No link", "The link that names this aperture."));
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
        // The bottom edge stays where it stands, as a pair fitted to faces stands on their bottom edges.
        ResizeLinkedApertures(edits, Vec2d{ 0.0f, sized.Y - aperture->HalfExtents.Y }, sized);
        return Run(context.Commands, MakeSetAperturesCommand(std::move(edits)));
    }

    PropertyEditResult ActInspector(EditorComponentInspectorContext& context, std::string_view key,
                                    std::string_view verb, std::string_view) const override
    {
        if (key != "aperture")
            return PropertyEditResult::Gone;
        const PersistentEntityId id = context.Scene.PersistentIdOf(context.Entity);
        if (verb == kQuarterTurn)
            return Run(context.Commands, MakeQuarterTurnApertureCommand(context.Document, id));
        const std::span<const ApertureClaim> claims = context.World.ApertureClaims(id);
        if (claims.size() != 1)
            return PropertyEditResult::Refused;
        return ActOnPair(context, claims.front().Link, verb);
    }
};

class WorldLinkEditorAdapter final : public IEditorComponentAdapter
{
public:
    ComponentTypeId Type() const override { return ResolveComponentTypeId<WorldLink>(); }
    bool AuthorsViewportAffordances() const override { return true; }

    // Each aperture outside the focused document, picking the link: with the
    // world scene focused, both. An aperture in the focused document draws itself.
    void BuildViewport(const EditorComponentContext& context, ViewportAffordanceOutput& output) const override
    {
        const WorldLink* link = context.Scene.GetRegistry().Components.TryGet<WorldLink>(context.Entity);
        if (link == nullptr)
            return;
        const Vec4 colour =
            StrokeColour(ShownAs(StateOfLink(*link, context.World.ValidationRecords())), context.Selected);
        std::optional<Vec3d> centres[2];
        const std::array ends{ std::pair{ link->ZoneA, link->EndpointA.Target },
                               std::pair{ link->ZoneB, link->EndpointB.Target } };
        for (std::size_t side = 0; side < ends.size(); ++side)
        {
            const LinkEnd end = FindLinkEnd(context.World, ends[side].first, ends[side].second);
            const auto aperture = ApertureAt(end);
            if (!aperture.has_value() || end.Document == &context.Document)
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
        if (link == nullptr)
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
        group.Children.push_back(CarriesLiveLightRow(link->CarriesLiveLight));
        group.Children.push_back(GravityRow(*link));
        group.Children.push_back(MinimumExitRiseRow(context.World, *link));
        group.Children.push_back(EndRow(context, kEndA, "End A", link->EndpointA.Target, link->ZoneA));
        group.Children.push_back(EndRow(context, kEndB, "End B", link->EndpointB.Target, link->ZoneB));
        if (!HoldsOneZone(manifest))
        {
            group.Children.push_back(spatial ? NoteProperty("zone_a", "Zone A", ZoneDisplayName(manifest, link->ZoneA))
                                             : ZoneChoiceRow("zone_a", "Zone A", manifest, link->ZoneA));
            group.Children.push_back(spatial ? NoteProperty("zone_b", "Zone B", ZoneDisplayName(manifest, link->ZoneB))
                                             : ZoneChoiceRow("zone_b", "Zone B", manifest, link->ZoneB));
        }
        const AuthoredLinkState state = StateOfLink(*link, context.World.ValidationRecords());
        group.Children.push_back(NoteProperty("state", "State",
                                              state == AuthoredLinkState::DemandOnly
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
        if (link == nullptr || (key != kEndA && key != kEndB))
            return std::nullopt;
        return Unclaimed(context.World, key == kEndA ? link->EndpointA.Target : link->EndpointB.Target);
    }

    PropertyEditResult SetInspectorValue(EditorComponentInspectorContext& context, std::string_view key,
                                         std::string_view value) const override
    {
        const WorldLink* link = std::as_const(context.Scene.GetRegistry()).Components.TryGet<WorldLink>(context.Entity);
        if (link == nullptr)
            return PropertyEditResult::Gone;
        WorldLink after = *link;
        bool understood = false;
        if (key == kEndA || key == kEndB)
        {
            const bool isA = key == kEndA;
            understood = PointEndAt(context, value, isA ? after.EndpointA : after.EndpointB, isA ? after.ZoneA : after.ZoneB);
        }
        else if (key == "directions")
            understood = SetIfParsed(after.Directions, ParseDirections(value));
        else if (key == kCarriesLiveLight)
            understood = SetIfParsed(after.CarriesLiveLight, ParseToggle(value));
        else if (key == kMinimumExitRise)
            understood = SetIfParsed(after.MinimumExitRise, ParseRise(value));
        else if (key == kGravity)
            understood = ParseRuntimeField(WorldLinkField(kGravity), value, &after);
        else if (key == "zone_a" || key == "zone_b")
            understood = SetIfParsed(key == "zone_a" ? after.ZoneA : after.ZoneB,
                                ZoneDisplayedAs(context.World.Manifest(), value));
        else
            return PropertyEditResult::Gone;
        if (!understood)
            return PropertyEditResult::Refused;
        return Commit(context, *link, after);
    }

    PropertyEditResult ActInspector(EditorComponentInspectorContext& context, std::string_view key,
                                    std::string_view verb, std::string_view) const override
    {
        const WorldLink* link = std::as_const(context.Scene.GetRegistry()).Components.TryGet<WorldLink>(context.Entity);
        if (link == nullptr)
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

    void PrepareAdded(const EditorComponentInspectorContext& context, std::span<std::byte> added) const override
    {
        EditAddedAs<WorldLink>(added, [&](WorldLink& link) { link.Id = context.World.MintLinkId(); });
    }

private:
    // Apertures in a zone that no link names, and the end's own aperture, so
    // picking it again is not refused.
    static EntityReferenceFilter Unclaimed(WorldDocument& world, PersistentEntityId current)
    {
        return EntityReferenceFilter{
            .Within = nullptr,
            .Admits = [&world, current](const EntityReferenceSubject& subject) {
                if (!subject.Document.GetRegistry().Zone.IsValid()
                    || !subject.Components.HasComponent<LinkAperture>(subject.Entity))
                    return false;
                const PersistentEntityId id = subject.Document.GetScene().PersistentIdOf(subject.Entity);
                return id == current || world.ApertureClaims(id).empty();
            },
        };
    }

    // False when `value` names no aperture this end may hold. An empty value clears the end and keeps its zone.
    static bool PointEndAt(EditorComponentInspectorContext& context, std::string_view value, PersistableRef& end,
                           ZoneId& zone)
    {
        const PersistentEntityId current = end.Target;
        end = {};
        if (value.empty())
            return true;
        const std::optional<PersistentEntityId> target = PersistentEntityIdFromString(value);
        if (!target.has_value())
            return false;
        const std::optional<EntityReferenceSubject> aperture =
            AdmittedEntityReference(context.World, Unclaimed(context.World, current), *target);
        const ZoneId held = aperture.has_value() ? aperture->Document.GetRegistry().Zone : ZoneId{};
        if (!held.IsValid())
            return false;
        end.Target = *target;
        zone = held;
        return true;
    }

    template <typename T>
    static bool SetIfParsed(T& field, const std::optional<T>& parsed)
    {
        if (parsed.has_value())
            field = *parsed;
        return parsed.has_value();
    }

    static std::optional<float> ParseRise(std::string_view value)
    {
        const std::optional<double> metres = ParseNumber(value);
        if (!metres.has_value() || !std::isfinite(*metres) || *metres < 0.0)
            return std::nullopt;
        return static_cast<float>(*metres);
    }

    static PropertyNode CarriesLiveLightRow(bool on)
    {
        const RuntimeField& field = WorldLinkField(kCarriesLiveLight);
        return ToggleProperty(std::string(kCarriesLiveLight), RuntimeFieldLabel(field), on,
                              std::string(field.Tooltip));
    }

    static PropertyNode GravityRow(const WorldLink& link)
    {
        const RuntimeField& field = WorldLinkField(kGravity);
        const std::vector<DataEnumChoice> choices = RuntimeFieldChoices(field);
        std::vector<std::string_view> names(choices.size());
        std::ranges::transform(choices, names.begin(), &DataEnumChoice::DisplayName);
        const auto chosen = std::ranges::find(choices, FormatRuntimeField(field, &link), &DataEnumChoice::Value);
        // Past the last for a value no option has, which the row shows as no choice made.
        return ChoiceProperty(std::string(kGravity), RuntimeFieldLabel(field), names,
                              static_cast<std::size_t>(chosen - choices.begin()), std::string(field.Tooltip));
    }

    static bool MayComeUpOutOfAFloor(WorldDocument& world, const WorldLink& link, DockSide side)
    {
        const bool isA = side == DockSide::A;
        const PersistentEntityId target = isA ? link.EndpointA.Target : link.EndpointB.Target;
        if (!target.IsValid() || !LetsTravellerOut(side, link.Directions))
            return false;
        const auto aperture = ApertureAt(FindLinkEnd(world, isA ? link.ZoneA : link.ZoneB, target));
        const bool endIsUnknown = !aperture.has_value();
        return endIsUnknown || ApertureFacesUp(MakeApertureFrame(aperture->first, aperture->second), Vec3d::Up());
    }

    static std::optional<std::string_view> WhyRiseHasNoEffect(WorldDocument& world, const WorldLink& link)
    {
        if (!HelpsOutOfAFloor(link))
            return "Gravity turns with the doorway, so this has no effect.";
        if (!MayComeUpOutOfAFloor(world, link, DockSide::A) && !MayComeUpOutOfAFloor(world, link, DockSide::B))
            return "Nothing comes up out of a floor through this link, so this has no effect.";
        return std::nullopt;
    }

    static PropertyNode MinimumExitRiseRow(WorldDocument& world, const WorldLink& link)
    {
        const RuntimeField& field = WorldLinkField(kMinimumExitRise);
        const std::optional<std::string_view> whyInert = WhyRiseHasNoEffect(world, link);
        const std::string tooltip = whyInert ? std::format("{} {}", *whyInert, field.Tooltip) : std::string(field.Tooltip);
        return PropertyNode{ .Key = std::string(kMinimumExitRise),
                             .Descriptor = { .Kind = PropertyKind::Number,
                                             .Label = RuntimeFieldLabel(field),
                                             .Tooltip = tooltip,
                                             .Min = 0.0,
                                             .Step = 0.05,
                                             .ReadOnly = whyInert.has_value() },
                             .Value = NumberText(link.MinimumExitRise) };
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

} // namespace

std::unique_ptr<IEditorComponentAdapter> MakeLinkApertureEditorAdapter()
{
    return std::make_unique<LinkApertureEditorAdapter>();
}

std::unique_ptr<IEditorComponentAdapter> MakeWorldLinkEditorAdapter()
{
    return std::make_unique<WorldLinkEditorAdapter>();
}
