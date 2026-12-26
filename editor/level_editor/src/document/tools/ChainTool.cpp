#include "document/tools/ChainTool.h"

#include "document/EditorDocument.h"
#include "document/interactions/ChainDragInteraction.h"
#include "document/placement/PlacementCommand.h"
#include "document/placement/PlacementResolver.h"
#include "document/placement/PlacementSession.h"
#include "interaction/InteractionHost.h"
#include "properties/SettingProperties.h"
#include "resources/ActiveResources.h"
#include "tools/ToolContext.h"

#include <math/Angle.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>

namespace
{
constexpr ResourceRole kRoles[] = { { .Role = "Link", .Type = AssetType::Scene, .Primary = true } };
constexpr std::array<std::string_view, 2> kJoints = { "Ball", "Swing and twist" };
constexpr std::array<JointKind, 2> kJointKinds = { JointKind::Ball, JointKind::SwingTwist };
constexpr double kLongest = 100.0;
constexpr double kTightest = 10000.0; // newton metres

struct SettingNumber
{
    std::string_view Key;
    float ChainSettings::* Of;
    double Most;
};
constexpr SettingNumber kNumbers[] = {
    { "length", &ChainSettings::Length, kLongest },
    { "spacing", &ChainSettings::Spacing, kLongest },
    { "grip", &ChainSettings::Grip, kTightest },
};

PlacementSubject LinkOf(const std::string& prefab)
{
    return { .What = PlacementSubject::Kind::SceneSource, .Key = prefab };
}

std::string Summary(const ChainPlan& plan)
{
    std::string text = std::format("{} links, {:.2f} m", plan.Links.size(), (plan.To.Point - plan.From.Point).Magnitude());
    if (plan.IsHeldStill())
        return text + ". Nothing at either end can move, so it is made taut, with no tie";
    if (plan.Links.size() > static_cast<std::size_t>(kMostSteadyLinks))
        text += std::format(". Past {} links the joints open up when a heavy weight swings", kMostSteadyLinks);
    return text;
}
} // namespace

ITool::Shortcut ChainTool::GetShortcut() const { return { SDLK_H, {} }; }

std::span<const ResourceRole> ChainTool::Resources() const { return kRoles; }

void ChainTool::Hang(ToolContext& ctx, const ChainEnd& from)
{
    const AssetRef& held = ctx.Resources.Active(AssetType::Scene);
    if (!held.IsValid())
    {
        ctx.Placement.Withdraw();
        return;
    }
    if (ctx.Placement.Phase() == PlacementPhase::Idle || held.Path != Prefab)
    {
        Prefab = held.Path;
        Link.Refusal = PlacementRefusal(LinkOf(Prefab), EntityId{}, ctx.Document);
        if (Link.Refusal.empty())
            Link = ReadChainLink(Prefab, ctx.Document);
    }
    if (!Link.Refusal.empty())
    {
        ctx.Placement.Aim({ .Subject = LinkOf(Prefab), .Site = UprightSite(from.Point), .Refusal = Link.Refusal });
        return;
    }
    const ChainEnd loose{ .Point = from.Point - Vec3d::Up() * Settings.Length };
    ctx.Placement.Aim(PendingChain(LinkOf(Prefab), PlanChain(Link.Link, Settings, from, loose)));
}

void ChainTool::OnDeactivate(ToolContext& ctx) { ctx.Placement.Clear(); }

void ChainTool::OnCancel(ToolContext& ctx) { ctx.Placement.Clear(); }

void ChainTool::OnResourceChanged(ToolContext& ctx, AssetType type)
{
    if (type == AssetType::Scene)
        Reaim(ctx);
}

void ChainTool::Reaim(ToolContext& ctx)
{
    if (const PendingPlacement* pending = ctx.Placement.Pending())
        Hang(ctx, pending->Chain ? pending->Chain->From : ChainEnd{ .Point = pending->Site.Point });
}

InputConsumed ChainTool::OnHover(ToolContext& ctx, EditorViewport& viewport, Vec2d pos)
{
    const std::optional<PlacementLanding> landing =
        PlacementLandingAt(ctx.Picking, viewport, pos, ctx.Scene, ctx.Grid, PlacementStance::Upright);
    if (landing)
        Hang(ctx, ReadChainEnd(ctx.Document, *landing));
    else
        ctx.Placement.Withdraw();
    return ctx.Placement.Pending() != nullptr ? InputConsumed::Yes : InputConsumed::No;
}

void ChainTool::OnHoverEnd(ToolContext& ctx) { ctx.Placement.Withdraw(); }

InputConsumed ChainTool::OnClick(ToolContext& ctx, EditorViewport&, const PointerEvent&)
{
    if (ctx.Placement.Pending() == nullptr)
        return InputConsumed::No;
    (void)PlacePending(ctx.Placement, ctx.Document, ctx.Selection, ctx.Commands);
    return InputConsumed::Yes;
}

std::unique_ptr<IInteraction> ChainTool::BeginDrag(ToolContext& ctx, EditorViewport&, const PointerEvent&)
{
    const PendingPlacement* pending = ctx.Placement.Pending();
    if (pending == nullptr || !pending->Chain)
        return nullptr;
    return std::make_unique<ChainDragInteraction>(*pending);
}

std::vector<PropertyNode> ChainTool::Parameters(const ToolContext&) const
{
    const bool isLimited = Settings.Kind == JointKind::SwingTwist;
    std::vector<PropertyNode> rows{
        NumberProperty("length", "Length", Settings.Length, 0.0, kLongest, 0.1,
                       "Metres a click hangs it down. A drag takes its length from where it ends. "
                       "A chain does not pass through a portal."),
        NumberProperty("spacing", "Spacing", Settings.Spacing, 0.0, kLongest, 0.01,
                       "Metres from one link to the next. Zero takes it from the link's collider: "
                       "round ends overlap and flat ends touch."),
        ToggleProperty("turn_every_other", "Turn every other link", Settings.TurnsEveryOther,
                       "Turns every second link a quarter, as the links of a real chain are."),
        ChoiceProperty("joint", "Joint", kJoints, isLimited ? 1 : 0,
                       "Ball turns freely. Swing and twist leans only so far and never spins."),
    };
    if (isLimited)
        rows.push_back(NumberProperty("lean", "Lean", std::round(ToDegrees(Settings.Lean)), 1.0, 180.0, 1.0,
                                      "Degrees each link leans from the one before it, counted from how the chain is "
                                      "placed. Place it hanging."));
    rows.push_back(NumberProperty("grip", "Grip", Settings.Grip, 0.0, kTightest, 0.05,
                                  "Newton metres each joint resists turning with, so that the chain comes to rest. At 1 a "
                                  "5 kilogram chain of two metres stops in about 20 seconds, where at 0 it swings for a "
                                  "minute and a half. Much more than that stops it no sooner."));
    rows.push_back(ToggleProperty("tie", "Tie", Settings.IsTied,
                                  "Adds a distance joint from end to end, so that a weight does not stretch the chain."));
    return rows;
}

PropertyEditResult ChainTool::SetParameter(ToolContext& ctx, std::string_view key, std::string_view value)
{
    const PropertyEditResult result = Set(key, value);
    if (result == PropertyEditResult::Applied)
        Reaim(ctx);
    return result;
}

PropertyEditResult ChainTool::Set(std::string_view key, std::string_view value)
{
    const auto take = [](const auto& parsed, auto& setting) {
        if (!parsed)
            return PropertyEditResult::Refused;
        setting = static_cast<std::remove_reference_t<decltype(setting)>>(*parsed);
        return PropertyEditResult::Applied;
    };
    if (const SettingNumber* number = std::ranges::find(kNumbers, key, &SettingNumber::Key);
        number != std::ranges::end(kNumbers))
        return take(ParseNumber(value, 0.0, number->Most), Settings.*number->Of);
    if (key == "turn_every_other")
        return take(ParseToggle(value), Settings.TurnsEveryOther);
    if (key == "tie")
        return take(ParseToggle(value), Settings.IsTied);
    if (key == "lean")
    {
        double degrees = 0.0;
        const PropertyEditResult result = take(ParseNumber(value, 1.0, 180.0), degrees);
        if (result == PropertyEditResult::Applied)
            Settings.Lean = ToRadians(static_cast<float>(degrees));
        return result;
    }
    if (key == "joint")
    {
        std::size_t choice = 0;
        const PropertyEditResult result = take(ParseChoice(value, kJoints), choice);
        if (result == PropertyEditResult::Applied)
            Settings.Kind = kJointKinds[choice];
        return result;
    }
    return PropertyEditResult::Gone;
}

std::string ChainTool::Hint(const ToolContext& ctx) const
{
    const PendingPlacement* pending = ctx.Placement.Pending();
    if (pending != nullptr && !pending->Refusal.empty())
        return "Can't make a chain of this: " + pending->Refusal;
    if (!ctx.Resources.Active(AssetType::Scene).IsValid())
        return "Pick a link prefab: one thing with a collider and a Rigid Body whose motion is Dynamic";
    if (pending == nullptr || !pending->Chain)
        return "Click to hang a chain, or drag to run one to another point. A chain does not pass through a portal";
    return Summary(*pending->Chain)
         + (ctx.Interactions.IsActive() ? ". Release to make it" : ". Click to hang it, or drag to where it ends");
}
