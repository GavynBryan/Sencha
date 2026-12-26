#include "AnimationLenses.h"

#include "authoring/AnimationBlendPadTool.h"
#include "authoring/AnimationPreviewWorkspace.h"
#include "authoring/AnimationTimelineLanes.h"

#include "actions/ActionOffer.h"

#include <assets/runtime/RuntimeAssets.h>
#include <ui/UiService.h>

#include <algorithm>
#include <iterator>
#include <utility>

namespace
{
WorkspaceSelectionFacet CardOf(std::string title, IPropertySource& source)
{
    return { .Title = std::move(title), .Sections = { { .Heading = {}, .Source = &source } } };
}
} // namespace

AnimationLenses::AnimationLenses(AnimationPreviewWorkspace& workspace, RuntimeAssets& assets, UiService* ui,
                                 ProjectFileSteps* files, std::function<void(const std::string&)> openDocument)
    : Workspace(workspace)
    , RuleCard(workspace, openDocument)
    , LayerCard(workspace)
    , FlowCard(workspace, openDocument)
    , BlendCard(workspace)
    , RootMotionCard(workspace)
    , FactCard(workspace)
    , RequestCard(workspace)
    , EventLens(workspace)
    , BodyLens(workspace,
               [&workspace, &assets](const std::string& skeleton, const std::string& wanted) {
                   return ReadMeshOn(assets.Registry, workspace.Content.Of(AssetType::SkinnedMesh), skeleton, wanted);
               },
               files)
{
    if (ui != nullptr && ui->IsReady())
        BlendPad = std::make_unique<AnimationBlendPadTool>(*ui, workspace);
    Views = SimulationViews();
    std::ranges::move(AuthoringViews(), std::back_inserter(Views));
}

AnimationLenses::~AnimationLenses() = default;

void AnimationLenses::Offer(ActionCatalog& catalog, ActionContext& actions, std::function<void(AnimationLens)> show)
{
    for (const View& view : Views)
        OfferAction(catalog, actions,
                    { .Id = std::string(view.Action), .Label = std::string(view.Label), .Category = "Lens" },
                    { .Invoke = [show, lens = view.Lens] { show(lens); },
                      .Checked = [this, lens = view.Lens] { return Shown_ == lens; } });
}

void AnimationLenses::Show(AnimationLens lens)
{
    // A retime on the deck ends with nothing kept when its lens goes.
    if (lens != Shown_)
        EventLens.CancelMove();
    Shown_ = lens;
}

WorkspaceOperationFacet AnimationLenses::Operation() const
{
    const View& shown = ShownView();
    WorkspaceOperationFacet facet{ .Name = std::string(shown.Label), .Hint = std::string(shown.Hint) };
    for (const View& view : Views)
        facet.Choices.push_back(
            { .Label = std::string(view.Label), .Action = std::string(view.Action), .Current = view.Lens == Shown_ });
    return facet;
}

void AnimationLenses::Pick(const AnimationLanePick& pick)
{
    if (const View& view = Of(*pick.Lens); view.Picked)
        view.Picked(pick);
}

void AnimationLenses::MoveTo(UiSurfaceId content)
{
    if (BlendPad != nullptr)
        BlendPad->MoveTo(content);
}

bool AnimationLenses::ShowsOnBody(const DocumentRef& document) const
{
    const AnimRigData* rig = Workspace.Rig.Data();
    return rig != nullptr && !rig->AnatomyPath.empty() && document.Source == &Workspace.Documents.Store()
        && document.Key == rig->AnatomyPath;
}

const AnimationLenses::View& AnimationLenses::Of(AnimationLens lens) const
{
    return *std::ranges::find(Views, lens, &View::Lens);
}

std::vector<AnimationLenses::View> AnimationLenses::SimulationViews()
{
    using Card = std::optional<WorkspaceSelectionFacet>;
    const auto simulation = [this]() -> AnimationPreviewSession& { return Workspace.Rig.Simulation; };
    const auto navigation = [this]() -> AnimationNavigation& { return Workspace.Rig.Navigation; };
    const auto onLayer = [navigation](const AnimationLanePick& pick) { navigation().Layer = pick.Layer; };
    return {
        { .Lens = AnimationLens::Rules, .Action = "animation.lens.rules", .Label = "Rules",
          .Hint = "Inspect a rule to see why it won or lost; the deck's lane shows what won the layer",
          .Card = [this] {
              WorkspaceSelectionFacet card = CardOf(RuleCard.Title(), RuleCard);
              card.Details = { { .Heading = "This tick", .Source = &RuleCard.Decisions() } };
              return Card{ std::move(card) };
          },
          .Lanes = [=](std::vector<TimelineLane>& lanes) {
              lanes.push_back(AnimationDecisionLane(simulation(), navigation().Layer, navigation().Rule));
          },
          .Picked = [=](const AnimationLanePick& pick) {
              navigation().Layer = pick.Layer;
              navigation().Rule = pick.Index;
          },
          .StepBack = [=] { return std::exchange(navigation().Rule, -1) >= 0; } },
        { .Lens = AnimationLens::Layers, .Action = "animation.lens.layers", .Label = "Layers",
          .Hint = "Inspect a layer for its weight and mask; pick a joint to mask it",
          .Card = [this] { return Card{ CardOf(LayerCard.Title(), LayerCard) }; },
          // What won each layer.
          .Lanes = [=](std::vector<TimelineLane>& lanes) {
              const AnimBoundRig* rig = simulation().Rig();
              for (std::size_t layer = 0; rig != nullptr && layer < rig->Layers.size(); ++layer)
                  lanes.push_back(AnimationDecisionLane(simulation(), layer,
                                                        layer == navigation().Layer ? navigation().Rule : -1));
          },
          .StepBack = [this] { return LayerCard.StepBack(); } },
        { .Lens = AnimationLens::Flow, .Action = "animation.lens.flow", .Label = "Flow",
          .Hint = "The deck's lane shows the sections the layer played; Edit opens the flow as a sheet",
          .Card = [this] { return Card{ CardOf(FlowCard.Title(), FlowCard) }; },
          .Lanes = [=](std::vector<TimelineLane>& lanes) {
              lanes.push_back(AnimationFlowLane(simulation(), navigation().Layer));
          },
          .Picked = onLayer },
        { .Lens = AnimationLens::Blends, .Action = "animation.lens.blends", .Label = "Blends",
          .Hint = "Drag the pad to move a blendspace; the deck's lane shows each blend as long as it ran",
          .Card = [this] {
              WorkspaceSelectionFacet card = CardOf("Blends", BlendCard);
              card.Details = { { .Heading = "Overrides and A/B", .Source = &BlendCard.Comparison() } };
              return Card{ std::move(card) };
          },
          .Lanes = [=](std::vector<TimelineLane>& lanes) {
              lanes.push_back(AnimationBlendLane(simulation(), navigation().Layer));
          },
          .Picked = onLayer,
          .Tool = BlendPad.get() },
        { .Lens = AnimationLens::RootMotion, .Action = "animation.lens.root_motion", .Label = "Root motion",
          .Hint = "Move the character to see how far its clips carry it; the deck plots carried against achieved",
          .Card = [this] { return Card{ CardOf("Root motion", RootMotionCard) }; },
          .Lanes = [=](std::vector<TimelineLane>& lanes) {
              std::ranges::move(AnimationTravelLanes(simulation()), std::back_inserter(lanes));
          } },
        { .Lens = AnimationLens::Facts, .Action = "animation.lens.facts", .Label = "Facts",
          .Hint = "Drive an input fact for the next tick; Plot puts a fact along the deck",
          .Card = [this] { return Card{ CardOf("Facts", FactCard) }; },
          .Lanes = [this, simulation](std::vector<TimelineLane>& lanes) {
              if (!FactCard.Plotted().empty())
                  lanes.push_back(AnimationFactLane(simulation(), FactCard.Plotted()));
          } },
        { .Lens = AnimationLens::Requests, .Action = "animation.lens.requests", .Label = "Requests",
          .Hint = "Issue a request on the next tick, or cancel a live one; the deck's lane shows each as long as it lived",
          .Card = [this] { return Card{ CardOf("Requests", RequestCard) }; },
          .Lanes = [=](std::vector<TimelineLane>& lanes) { lanes.push_back(AnimationRequestLane(simulation())); },
          .Picked = onLayer },
    };
}

std::vector<AnimationLenses::View> AnimationLenses::AuthoringViews()
{
    return {
        { .Lens = AnimationLens::Events, .Action = "animation.lens.events", .Label = "Events",
          .Hint = "E adds an event at the playhead",
          .Card = [this] { return EventLens.Card(); },
          .Marks = [this](double end) { return EventLens.Marks(end); },
          .Documents = [this] { return EventLens.Documents(); },
          .CanDelete = [this] { return EventLens.CanDelete(); },
          .Delete = [this] { EventLens.Delete(); },
          .StepBack = [this] { return EventLens.Unpick(); } },
        { .Lens = AnimationLens::Body, .Action = "animation.lens.body", .Label = "Body",
          .Hint = "Click a ghost to keep it. Drag a part's ends, its width, or the edges of how far it bends",
          .Card = [this] { return std::optional(BodyLens.Card()); },
          .Documents = [this] { return BodyLens.Documents(); },
          .CanDelete = [this] { return BodyLens.CanDelete(); },
          .Delete = [this] { BodyLens.Delete(); },
          .StepBack = [this] { return BodyLens.StepBack(); },
          .Tool = &BodyLens.Tool() },
    };
}
