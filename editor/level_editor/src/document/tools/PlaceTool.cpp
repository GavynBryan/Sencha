#include "document/tools/PlaceTool.h"

#include "authoring/PlaceIcons.h"
#include "icons/IconNames.h"

#include "document/DocumentSerialization.h"
#include "document/interactions/PlaceCarryInteraction.h"
#include "document/interactions/PlaceTurnInteraction.h"
#include "document/interactions/PlacementAiming.h"
#include "document/placement/PlacementCommand.h"
#include "document/placement/PlacementSession.h"
#include "properties/SettingProperties.h"
#include "resources/ActiveResources.h"
#include "tools/ToolContext.h"

#include <math/Angle.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>

namespace
{
constexpr std::array<std::string_view, 3> kTurnSteps = { "15", "45", "90" };
constexpr std::array<float, 3> kTurnStepDegrees = { 15.0f, 45.0f, 90.0f };
constexpr ResourceRole kPrefab[] = { { .Role = "Prefab", .Type = AssetType::Scene, .Primary = true } };

} // namespace

ITool::Shortcut PlaceTool::GetShortcut() const { return { SDLK_P, {} }; }

std::span<const ResourceRole> PlaceTool::Resources() const
{
    return Chosen.Source == PlaceSource::Prefab ? std::span<const ResourceRole>(kPrefab) : Rules().PlacedWith;
}

void PlaceTool::RefreshKinds() const
{
    std::vector<PlaceKind> kinds;
    for (const auto& serializer : EditorSceneSerializers().Entries())
        if (const ComponentPlacementFacts facts = serializer->Placement(); !facts.Label.empty())
            kinds.push_back({ .Label = std::string(facts.Label),
                              .What = { PlaceSource::Component, std::string(serializer->JsonKey()) },
                              .Icon = PlaceIconOf(*serializer) });
    // Registration order differs between the engine's and a module's
    // components; by label, the wheel reads the same however they arrived.
    std::ranges::sort(kinds, {}, &PlaceKind::Label);
    kinds.insert(kinds.begin(), { PlaceKind{ .Label = "Prefab", .What = {}, .Icon = IconId::Model },
                                  PlaceKind{ .Label = "Empty", .What = { PlaceSource::Empty }, .Icon = IconId::Empty } });
    const auto same = [](const PlaceKind& a, const PlaceKind& b) { return a.What == b.What && a.Icon == b.Icon; };
    if (std::ranges::equal(kinds, Kinds, same))
        return;
    Kinds = std::move(kinds);
    KindChoices.clear();
    for (const PlaceKind& kind : Kinds)
        KindChoices.push_back({ .Label = kind.Label, .Icon = kind.Icon });
}

std::span<const ITool::Variant> PlaceTool::GetVariants() const
{
    RefreshKinds();
    return KindChoices;
}

int PlaceTool::GetActiveVariant(const ToolContext&) const
{
    RefreshKinds();
    const auto found = std::ranges::find(Kinds, Chosen, &PlaceKind::What);
    return found != Kinds.end() ? static_cast<int>(found - Kinds.begin()) : 0;
}

void PlaceTool::SelectVariant(ToolContext& ctx, std::size_t index)
{
    RefreshKinds();
    const PlacementPose posedBefore = Rules().Pose;
    if (index < Kinds.size())
        Chosen = Kinds[index].What;
    // A site found for the other pose may be no place for this one: the next move finds its own.
    if (Rules().Pose == posedBefore)
        Reaim(ctx);
    else
        ctx.Placement.Withdraw();
}

const std::string* PlaceTool::ChosenLabel() const
{
    RefreshKinds();
    const auto found = std::ranges::find(Kinds, Chosen, &PlaceKind::What);
    return found != Kinds.end() ? &found->Label : nullptr;
}

std::optional<PlacementSubject> PlaceTool::Subject(const ToolContext& ctx) const
{
    switch (Chosen.Source)
    {
    case PlaceSource::Prefab:
        if (const AssetRef& prefab = ctx.Resources.Active(AssetType::Scene); prefab.IsValid())
            return PlacementSubject{ .What = PlacementSubject::Kind::SceneSource, .Key = prefab.Path };
        return std::nullopt;
    case PlaceSource::Empty:
        return PlacementSubject{ .What = PlacementSubject::Kind::Entity, .Key = {} };
    case PlaceSource::Component:
    {
        const std::span<const ResourceRole> placedWith = Rules().PlacedWith;
        return PlacementSubject{ .What = PlacementSubject::Kind::Entity,
                                 .Key = Chosen.ComponentKey,
                                 .HeldAssetPath = placedWith.empty() ? std::string{}
                                                                     : ctx.Resources.Active(placedWith.front().Type).Path };
    }
    }
    return std::nullopt;
}

void PlaceTool::Reaim(ToolContext& ctx)
{
    const PendingPlacement* pending = ctx.Placement.Pending();
    if (pending == nullptr || ctx.Placement.Phase() != PlacementPhase::Aiming)
        return;
    if (const std::optional<PlacementSubject> subject = Subject(ctx))
        ctx.Placement.Aim(*subject, pending->Site, RestingYaw, ctx.Document, pending->LandedOn);
    else
        ctx.Placement.Withdraw();
}

void PlaceTool::OnDeactivate(ToolContext& ctx)
{
    ctx.Placement.Clear();
}

void PlaceTool::OnCancel(ToolContext& ctx)
{
    ctx.Placement.Clear();
}

void PlaceTool::OnResourceChanged(ToolContext& ctx, AssetType type)
{
    if (std::ranges::find(Resources(), type, &ResourceRole::Type) != Resources().end())
        Reaim(ctx);
}

InputConsumed PlaceTool::OnHover(ToolContext& ctx, EditorViewport& viewport, Vec2d pos)
{
    const std::optional<PlacementSubject> subject = Subject(ctx);
    if (!subject.has_value())
    {
        ctx.Placement.Withdraw();
        return InputConsumed::No;
    }
    return AimPlacementAt(ctx, viewport, pos, *subject, RestingYaw, Stance) ? InputConsumed::Yes : InputConsumed::No;
}

void PlaceTool::OnHoverEnd(ToolContext& ctx)
{
    ctx.Placement.Withdraw();
}

InputConsumed PlaceTool::OnClick(ToolContext& ctx, EditorViewport&, const PointerEvent&)
{
    // The pending placement was settled at the press; the click makes it.
    if (ctx.Placement.Phase() != PlacementPhase::Aiming)
        return InputConsumed::No;
    (void)PlacePending(ctx.Placement, ctx.Document, ctx.Selection, ctx.Commands);
    return InputConsumed::Yes;
}

std::unique_ptr<IInteraction> PlaceTool::BeginDrag(ToolContext& ctx, EditorViewport&, const PointerEvent&)
{
    if (!ctx.Placement.BeginTurn())
        return nullptr;
    return std::make_unique<PlaceTurnInteraction>(ToRadians(kTurnStepDegrees[TurnStep]), RestingYaw);
}

std::unique_ptr<IInteraction> PlaceTool::TakeHandedGesture(ToolContext& ctx)
{
    // What arrives carried is a prefab, now the one in hand.
    Chosen = PlaceChoice{ .Source = PlaceSource::Prefab };
    const std::optional<PlacementSubject> subject = Subject(ctx);
    if (!subject.has_value())
        return nullptr;
    return std::make_unique<PlaceCarryInteraction>(*subject, RestingYaw, Stance);
}

std::vector<PropertyNode> PlaceTool::Parameters(const ToolContext&) const
{
    std::vector<PropertyNode> parameters{
        NumberProperty("yaw", "Yaw", std::round(ToDegrees(RestingYaw)), 0.0, 359.0, 1.0,
                       "Degrees the next placement turns about its up axis; dragging from the spot turns it"),
        ChoiceProperty("turn_step", "Turn step", kTurnSteps, TurnStep,
                       "Degrees a drag turns by between stops while snapping is on")
    };
    if (!LiesOnSurface())
        parameters.push_back(
            ToggleProperty("align_to_surface", "Align to surface", Stance == PlacementStance::OutFromSurface,
                           "Stands it out from the wall, ceiling or slope under the pointer. Off, it stands upright "
                           "on everything"));
    return parameters;
}

PropertyEditResult PlaceTool::SetParameter(ToolContext& ctx, std::string_view key, std::string_view value)
{
    if (key == "yaw")
    {
        const std::optional<double> degrees = ParseNumber(value, 0.0, 359.0);
        if (!degrees.has_value())
            return PropertyEditResult::Refused;
        RestingYaw = NormalizedYaw(ToRadians(static_cast<float>(*degrees)));
        Reaim(ctx);
        return PropertyEditResult::Applied;
    }
    if (key == "turn_step")
    {
        const std::optional<std::size_t> choice = ParseChoice(value, kTurnSteps);
        if (!choice.has_value())
            return PropertyEditResult::Refused;
        TurnStep = *choice;
        return PropertyEditResult::Applied;
    }
    if (key == "align_to_surface" && !LiesOnSurface())
    {
        const std::optional<bool> on = ParseToggle(value);
        if (!on.has_value())
            return PropertyEditResult::Refused;
        Stance = *on ? PlacementStance::OutFromSurface : PlacementStance::Upright;
        return PropertyEditResult::Applied;
    }
    return PropertyEditResult::Gone;
}

std::string PlaceTool::Hint(const ToolContext& ctx) const
{
    const PendingPlacement* pending = ctx.Placement.Pending();
    if (pending != nullptr && !pending->Refusal.empty())
        return "Can't place this: " + pending->Refusal;
    if (ctx.Placement.Phase() == PlacementPhase::Turning)
        return ctx.Placement.TurnToward().has_value()
                   ? std::format("Release to place it facing {:.0f}°", ToDegrees(pending->Yaw))
                   : "Drag away from the spot, in a view that looks onto it, to turn it";
    if (!Subject(ctx).has_value())
        return "Pick a prefab to place";
    if (const std::string* label = ChosenLabel(); label != nullptr && Chosen.Source != PlaceSource::Prefab)
    {
        const bool vowel = std::string_view("AEIOU").find(label->front()) != std::string_view::npos;
        const std::string named = std::format("{} {}", vowel ? "an" : "a", *label);
        return LiesOnSurface() && pending == nullptr ? std::format("Point at a surface to place {}", named)
                                                     : std::format("Click to place {}, or drag to turn it", named);
    }
    return "Click to place, or drag to turn it";
}
