// A level without a world is a one-zone world: its document is zone
// kSceneLevelZone and holds its own links, which author, validate and reveal as
// a world's do.

#include "CapturedLog.h"

#include "WorkspaceFixture.h"

#include "authoring/EditorComponentAdapter.h"
#include "authoring/EntityReferences.h"
#include "authoring/LinkEditorAdapters.h"
#include "commands/CommandStack.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/LinkAuthoring.h"
#include "document/LinkCook.h"
#include "document/PlacedAcousticLinks.h"
#include "document/WorldDocument.h"
#include "document/commands/LinkPairCommands.h"
#include "operations/EditorOperations.h"
#include "operations/LevelOperations.h"
#include "operations/LevelTarget.h"
#include "problems/ProblemList.h"
#include "properties/PropertyTree.h"
#include "selection/SelectionContext.h"
#include "selection/SelectionService.h"
#include "viewport/GridSettings.h"
#include "workspace/LevelLocation.h"
#include "workspace/PartitionOutline.h"

#include <core/json/JsonParser.h>
#include <core/json/JsonStringify.h>
#include <core/logging/LoggingProvider.h>
#include <zone/WorldConnectionComponents.h>
#include <zone/WorldLinkValidation.h>
#include <zone/ZoneId.h>

#include <algorithm>
#include <filesystem>
#include <initializer_list>
#include <random>
#include <string>
#include <vector>

namespace
{
std::filesystem::path FreshFolder(std::string_view name)
{
    const std::filesystem::path folder = std::filesystem::temp_directory_path()
        / (std::string(name) + "_" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(folder);
    return folder;
}

bool HasRule(std::span<const ContentRiskRecord> records, std::string_view rule)
{
    return std::ranges::any_of(records, [&](const ContentRiskRecord& record) { return record.RuleId == rule; });
}

class StandaloneLevelLinkTest : public ::testing::Test
{
protected:
    static void SetUpTestSuite() { RegisterDocumentSerializers(); }

    void TearDown() override
    {
        std::error_code ignored;
        if (!Folder.empty())
            std::filesystem::remove_all(Folder, ignored);
    }

    [[nodiscard]] EditorDocument& Level() { return World.FocusDocument(); }
    [[nodiscard]] EditorScene& Scene() { return Level().GetScene(); }

    static LinkApertureSite Site(Vec3d at)
    {
        Transform3f frame = Transform3f::Identity();
        frame.Position = at;
        return { kSceneLevelZone, frame, Vec2d{ 1.0f, 2.0f } };
    }

    PlacedLink PlacePair()
    {
        PlacedLink placed = MakePlaceLinkCommand(World, Site({ -10, 2, 0 }), Site({ 10, 2, 0 }), WorldLink{},
                                                 &Selection);
        EXPECT_NE(placed.Command, nullptr);
        Stack.Execute(std::move(placed.Command));
        return placed;
    }

    [[nodiscard]] std::vector<const WorldLink*> Links()
    {
        std::vector<const WorldLink*> links;
        for (const EntityId entity : Scene().GetAllEntities())
            if (const WorldLink* link = Scene().GetRegistry().Components.TryGet<WorldLink>(entity))
                links.push_back(link);
        return links;
    }

    [[nodiscard]] std::size_t Apertures()
    {
        return static_cast<std::size_t>(std::ranges::count_if(Scene().GetAllEntities(), [&](EntityId entity) {
            return Scene().GetRegistry().Components.HasComponent<LinkAperture>(entity);
        }));
    }

    [[nodiscard]] const WorldLink* LinkKnownBy(PersistentEntityId id)
    {
        const EntityId entity = Scene().EntityWithPersistentId(id);
        return entity.IsValid() ? Scene().GetRegistry().Components.TryGet<WorldLink>(entity) : nullptr;
    }

    [[nodiscard]] const LinkAperture* ApertureOf(PersistentEntityId id)
    {
        const EntityId entity = Scene().EntityWithPersistentId(id);
        return entity.IsValid() ? Scene().GetRegistry().Components.TryGet<LinkAperture>(entity) : nullptr;
    }

    [[nodiscard]] std::vector<std::string> LinkRules(LinkId link) const
    {
        std::vector<std::string> rules;
        for (const ContentRiskRecord& record : World.ValidationRecords())
            if (record.Kind == ContentRiskSourceKind::Link && record.SourceId == link.Value)
                rules.push_back(record.RuleId);
        return rules;
    }

    EntityId AddAperture(Vec3d at)
    {
        const EntityId entity = Scene().CreateEntity(at);
        Scene().GetRegistry().Components.AddComponent(entity, LinkAperture{ Vec2d{ 1.0f, 2.0f } });
        Scene().RefreshDerivedTransforms();
        return entity;
    }

    // A wall standing on `foot`, thin along X, so its faces along X are upright.
    EntityId AddWall(Vec3d foot, float width, float height)
    {
        const EntityId entity = Scene().CreateBrush(foot + Vec3d{ 0, height * 0.5f, 0 },
                                                    Vec3d{ 0.25f, height * 0.5f, width * 0.5f });
        Scene().RefreshDerivedTransforms();
        return entity;
    }

    // A link as a level saved before its ends were picked holds it: no ends, no zones.
    EntityId AddBareLink()
    {
        WorldLink link;
        link.Id = World.MintLinkId();
        const EntityId entity = Scene().CreateEntity(Vec3d::Zero());
        Scene().GetRegistry().Components.AddComponent(entity, link);
        return entity;
    }

    EditorComponentInspectorContext Inspect(EntityId entity)
    {
        return { .World = World,
                 .Document = Level(),
                 .Scene = Scene(),
                 .Selection = Selection,
                 .Commands = Stack,
                 .Entity = entity };
    }

    EditorComponentContext Draw(EntityId entity)
    {
        Scene().RefreshDerivedTransforms();
        const Transform3f* transform = Scene().TryGetWorldTransform(entity);
        return { .World = World,
                 .Document = Level(),
                 .Scene = Scene(),
                 .Commands = Stack,
                 .Entity = entity,
                 .Transform = transform != nullptr ? *transform : Transform3f::Identity(),
                 .Selected = false };
    }

    LoggingProvider Logging;
    CapturedLog& Errors = Logging.AddSink<CapturedLog>();
    WorldDocument World{ Logging, WorldDocument::UserState::Ignored };
    SelectionContext Context;
    SelectionService Selection{ Context };
    CommandStack Stack;
    std::filesystem::path Folder;
};

TEST_F(StandaloneLevelLinkTest, ALevelIsZoneOneOfAOneZoneWorldAndHoldsItsLinks)
{
    EXPECT_FALSE(World.IsWorld());
    ASSERT_EQ(World.Manifest().Zones.size(), 1u);
    EXPECT_EQ(World.Manifest().Zones.front().Id, kSceneLevelZone);
    EXPECT_EQ(World.FocusZone(), kSceneLevelZone);
    EXPECT_EQ(World.ZoneDocument(kSceneLevelZone), &Level());
    EXPECT_EQ(Level().GetRegistry().Zone, kSceneLevelZone);
    EXPECT_EQ(&World.LinkHostDocument(), &Level());

    World.New();
    EXPECT_EQ(World.FocusZone(), kSceneLevelZone);
    EXPECT_EQ(&World.LinkHostDocument(), &Level());

    World.NewWorld("Links");
    EXPECT_EQ(&World.LinkHostDocument(), &World.WorldSceneDocument());
    EXPECT_NE(World.Manifest().Zones.front().Id, kSceneLevelZone);
}

TEST_F(StandaloneLevelLinkTest, TheEndPickerListsTheLevelsAperturesAndPickingOneNamesTheLevelsZone)
{
    const PersistentEntityId first = Scene().PersistentIdOf(AddAperture({ -4, 2, 0 }));
    const PersistentEntityId second = Scene().PersistentIdOf(AddAperture({ 4, 2, 0 }));
    const EntityId bare = AddBareLink();
    World.Revalidate();
    EXPECT_TRUE(HasRule(World.ValidationRecords(), LinkRule::NoApertures)) << "a link with no ends joins nothing";

    const std::unique_ptr<IEditorComponentAdapter> adapter = MakeWorldLinkEditorAdapter();
    EditorComponentInspectorContext context = Inspect(bare);
    const std::optional<EntityReferenceFilter> filter = adapter->ReferenceFilter(context, "endpoint_a");
    ASSERT_TRUE(filter.has_value());
    std::vector<std::string> offered;
    for (const EntityReferenceChoice& choice : EntityReferenceCandidates(World, *filter))
        offered.push_back(choice.Value);
    EXPECT_EQ(offered.size(), 2u);
    EXPECT_NE(std::ranges::find(offered, PersistentEntityIdToString(first)), offered.end());
    EXPECT_NE(std::ranges::find(offered, PersistentEntityIdToString(second)), offered.end());

    ASSERT_EQ(adapter->SetInspectorValue(context, "endpoint_a", PersistentEntityIdToString(first)),
              PropertyEditResult::Applied);
    ASSERT_EQ(adapter->SetInspectorValue(context, "endpoint_b", PersistentEntityIdToString(second)),
              PropertyEditResult::Applied);
    const WorldLink* link = Scene().GetRegistry().Components.TryGet<WorldLink>(bare);
    EXPECT_EQ(link->ZoneA, kSceneLevelZone);
    EXPECT_EQ(link->ZoneB, kSceneLevelZone);
    EXPECT_TRUE(LinkRules(link->Id).empty());
    EXPECT_EQ(StateOfLink(*link, World.ValidationRecords()), AuthoredLinkState::Linked);
    EXPECT_EQ(FindProperty(adapter->InspectorNodes(context), "zone_a"), nullptr) << "one zone has no zone rows";
}

TEST_F(StandaloneLevelLinkTest, PlaceAtWritesTheLinkIntoTheLevel)
{
    AddWall({ -10, 0, 0 }, 1.2f, 2.4f);
    const EntityId far = AddWall({ 10, 0, 0 }, 1.2f, 2.4f);
    const std::string near = PersistentEntityIdToString(Scene().PersistentIdOf(Scene().GetAllEntities().front()));
    LevelTarget level{ World, Stack };
    EditorOperations operations;
    std::vector<std::string> errors;
    ASSERT_TRUE(operations.Register("level", LevelOperations(level, operations), errors));
    const JsonValue answer = operations.Invoke(
        "link.place_at",
        *JsonParse(R"({"brush_a": ")" + near + R"(", "face_a": "east", "brush_b": ")"
                   + PersistentEntityIdToString(Scene().PersistentIdOf(far))
                   + R"(", "face_b": "west", "directions": "a_to_b", "minimum_exit_rise": 1.5, "gravity": "carried"})"));
    ASSERT_EQ(answer.Find("status")->AsString(), "ok") << JsonStringify(answer);
    EXPECT_TRUE(answer.Find("data")->Find("problems")->AsArray().empty()) << JsonStringify(answer);
    ASSERT_EQ(Links().size(), 1u);
    EXPECT_EQ(Links().front()->ZoneA, kSceneLevelZone);
    EXPECT_EQ(Links().front()->Directions, DockDirectionAToB);
    EXPECT_EQ(Links().front()->MinimumExitRise, 1.5f);
    EXPECT_EQ(Links().front()->Gravity, LinkGravity::Carried);
    EXPECT_EQ(Apertures(), 2u);
    Stack.Undo();
    EXPECT_TRUE(Links().empty());
}

TEST_F(StandaloneLevelLinkTest, PlaceAtRefusesAGravityItDoesNotKnow)
{
    const std::string near = PersistentEntityIdToString(Scene().PersistentIdOf(AddWall({ -10, 0, 0 }, 1.2f, 2.4f)));
    const std::string far = PersistentEntityIdToString(Scene().PersistentIdOf(AddWall({ 10, 0, 0 }, 1.2f, 2.4f)));
    LevelTarget level{ World, Stack };
    EditorOperations operations;
    std::vector<std::string> errors;
    ASSERT_TRUE(operations.Register("level", LevelOperations(level, operations), errors));
    const JsonValue answer =
        operations.Invoke("link.place_at", *JsonParse(R"({"brush_a": ")" + near + R"(", "face_a": "east", "brush_b": ")"
                                                      + far + R"(", "face_b": "west", "gravity": "sideways"})"));
    ASSERT_EQ(answer.Find("status")->AsString(), "error") << JsonStringify(answer);
    EXPECT_EQ(answer.Find("code")->AsString(), "operation.invalid_arguments") << JsonStringify(answer);
    EXPECT_TRUE(Links().empty());
}

TEST_F(StandaloneLevelLinkTest, ResizingOneApertureResizesItsPartner)
{
    const PlacedLink placed = PlacePair();
    std::vector<ApertureEdit> edits = LinkedApertures(World, Level(), placed.ApertureA);
    ASSERT_EQ(edits.size(), 2u);
    ResizeLinkedApertures(edits, Vec2d{ 0.0f, 0.0f }, Vec2d{ 1.5f, 2.0f });
    Stack.Execute(MakeSetAperturesCommand(std::move(edits)));
    EXPECT_EQ(ApertureOf(placed.ApertureA)->HalfExtents, (Vec2d{ 1.5f, 2.0f }));
    EXPECT_EQ(ApertureOf(placed.ApertureB)->HalfExtents, (Vec2d{ 1.5f, 2.0f }));
    Stack.Undo();
    EXPECT_EQ(ApertureOf(placed.ApertureB)->HalfExtents, (Vec2d{ 1.0f, 2.0f }));
}

TEST_F(StandaloneLevelLinkTest, DuplicatingAndDeletingAPairAreOneStepEach)
{
    const PlacedLink placed = PlacePair();
    Stack.Execute(MakeDuplicateLinkPairCommand(World, placed.Link, Selection));
    ASSERT_EQ(Links().size(), 2u);
    EXPECT_EQ(Apertures(), 4u);
    for (const WorldLink* link : Links())
        EXPECT_TRUE(LinkRules(link->Id).empty());
    Stack.Undo();
    EXPECT_EQ(Links().size(), 1u);

    Stack.Execute(MakeDeleteLinkPairCommand(World, placed.Link, Selection));
    EXPECT_TRUE(Links().empty());
    EXPECT_EQ(Apertures(), 0u) << "the link and both apertures, all in one document";
    Stack.Undo();
    ASSERT_NE(LinkKnownBy(placed.Link), nullptr);
    EXPECT_NE(ApertureOf(placed.ApertureA), nullptr);
    EXPECT_NE(ApertureOf(placed.ApertureB), nullptr);
    EXPECT_TRUE(LinkRules(LinkKnownBy(placed.Link)->Id).empty());
    Stack.Redo();
    EXPECT_TRUE(Links().empty());
    EXPECT_EQ(Apertures(), 0u);
}

TEST_F(StandaloneLevelLinkTest, EachApertureIsDrawnOnce)
{
    const PlacedLink placed = PlacePair();
    ViewportAffordanceOutput output;
    MakeWorldLinkEditorAdapter()->BuildViewport(Draw(Scene().EntityWithPersistentId(placed.Link)), output);
    for (const PersistentEntityId aperture : { placed.ApertureA, placed.ApertureB })
        MakeLinkApertureEditorAdapter()->BuildViewport(Draw(Scene().EntityWithPersistentId(aperture)), output);
    ASSERT_EQ(output.PickProxies.size(), 2u);
    EXPECT_EQ(output.PickProxies[0].Entity, Scene().EntityWithPersistentId(placed.ApertureA));
    EXPECT_EQ(output.PickProxies[1].Entity, Scene().EntityWithPersistentId(placed.ApertureB));
}

TEST_F(StandaloneLevelLinkTest, SelectingALinkAndItsAperturesTogetherDrawsWhoArrivesOnce)
{
    const PlacedLink placed = PlacePair();
    GridSettings grid;
    EditorAffordanceService affordances(World, Selection, Stack, grid);
    ASSERT_TRUE(affordances.Registry().Register(MakeWorldLinkEditorAdapter()));
    ASSERT_TRUE(affordances.Registry().Register(MakeLinkApertureEditorAdapter()));
    const auto linesWith = [&](std::initializer_list<PersistentEntityId> selected) {
        std::vector<SelectableRef> refs;
        for (const PersistentEntityId id : selected)
            refs.push_back(SelectableRef::EntitySelection(Level().GetRegistry().Id,
                                                          Scene().EntityWithPersistentId(id)));
        Selection.SetSelection(std::move(refs));
        Scene().RefreshDerivedTransforms();
        ViewportAffordanceOutput output;
        affordances.Build(output);
        return output.Lines.size();
    };
    const std::size_t withTheLink = linesWith({ placed.Link });
    EXPECT_GT(withTheLink, linesWith({}));
    EXPECT_EQ(linesWith({ placed.Link, placed.ApertureA }), withTheLink);
    EXPECT_EQ(linesWith({ placed.ApertureA, placed.ApertureB, placed.Link }), withTheLink);
}

TEST_F(StandaloneLevelLinkTest, SoundPassesTheLinksTheGameWouldTakeAndNoOthers)
{
    constexpr ZoneId kCalled{ 7 };
    EXPECT_TRUE(LinksWithinFocus(World, kCalled).empty());
    const PlacedLink placed = PlacePair();
    World.Revalidate();
    const std::vector<AcousticLink> links = LinksWithinFocus(World, kCalled);
    ASSERT_EQ(links.size(), 1u);
    EXPECT_EQ(links[0].ZoneA, kCalled);
    EXPECT_EQ(links[0].ZoneB, kCalled);
    EXPECT_NEAR(links[0].FrameA.Origin.X, -10.0f, 1.0e-4f);
    EXPECT_NEAR(links[0].FrameB.Origin.X, 10.0f, 1.0e-4f);

    // Another link that names one of its apertures too: the game takes neither.
    const EntityId second = AddBareLink();
    WorldLink& claimsToo = *Scene().GetRegistry().Components.TryGet<WorldLink>(second);
    claimsToo.ZoneA = claimsToo.ZoneB = kSceneLevelZone;
    claimsToo.EndpointA.Target = placed.ApertureA;
    claimsToo.EndpointB.Target = Scene().PersistentIdOf(AddAperture({ 0, 2, 5 }));
    World.Revalidate();
    ASSERT_TRUE(HasRule(World.ValidationRecords(), LinkRule::ApertureClaimedTwice));
    EXPECT_TRUE(LinksWithinFocus(World, kCalled).empty());
}

TEST_F(StandaloneLevelLinkTest, AWorldsLinkInAZoneIsAnError)
{
    World.NewWorld("Links");
    const ZoneId zone = World.Manifest().Zones.front().Id;
    ASSERT_TRUE(World.SetFocusZone(zone));
    AddBareLink();
    World.Revalidate();
    EXPECT_TRUE(HasRule(World.ValidationRecords(), LinkRule::OutsideWorldScene));
    EXPECT_FALSE(HasRule(World.ValidationRecords(), LinkRule::NoApertures)) << "a world may hold a demand-only link";
}

TEST_F(StandaloneLevelLinkTest, SavingAsOrMovingTheLevelRenamesItsZone)
{
    Folder = FreshFolder("sencha_standalone_link_names");
    ASSERT_TRUE(World.SaveAs((Folder / "hall.sscene").string()));
    EXPECT_EQ(World.Manifest().Zones.front().Name, "hall");
    std::filesystem::rename(Folder / "hall.sscene", Folder / "atrium.sscene");
    World.FileMoved(Folder / "hall.sscene", Folder / "atrium.sscene");
    EXPECT_EQ(World.Manifest().Zones.front().Name, "atrium");
}

TEST_F(StandaloneLevelLinkTest, LoadingALevelValidatesItAndLeavingItForgetsItsClaims)
{
    Folder = FreshFolder("sencha_standalone_link_load");
    const PlacedLink placed = PlacePair();
    AddBareLink();
    ASSERT_TRUE(World.SaveAs((Folder / "pair.sscene").string()));

    WorldDocument reopened{ Logging, WorldDocument::UserState::Ignored };
    ASSERT_TRUE(reopened.Load((Folder / "pair.sscene").string()));
    EXPECT_TRUE(HasRule(reopened.ValidationRecords(), LinkRule::NoApertures));
    EXPECT_EQ(reopened.ApertureClaims(placed.ApertureA).size(), 1u);
    EXPECT_EQ(reopened.Manifest().Zones.front().Name, "pair");

    reopened.NewWorld("Elsewhere");
    EXPECT_TRUE(reopened.ApertureClaims(placed.ApertureA).empty());
    EXPECT_FALSE(reopened.LinkEntity(LinkKnownBy(placed.Link)->Id).IsValid());
}

TEST_F(StandaloneLevelLinkTest, AStandingLinkErrorLogsWhenItAppearsNotOnEveryEdit)
{
    const EntityId first = AddBareLink();
    World.Revalidate();
    EXPECT_EQ(Errors.Count(LogLevel::Error, LinkRule::NoApertures), 1u);

    AddWall({ 0, 0, 0 }, 2.0f, 3.0f);
    World.Revalidate();
    World.Revalidate();
    EXPECT_EQ(Errors.Count(LogLevel::Error, LinkRule::NoApertures), 1u) << "the same error standing is not said again";
    EXPECT_TRUE(HasRule(World.ValidationRecords(), LinkRule::NoApertures)) << "though it still stands";

    AddBareLink();
    World.Revalidate();
    EXPECT_EQ(Errors.Count(LogLevel::Error, LinkRule::NoApertures), 2u) << "only the new one";

    Scene().DestroyEntity(first);
    World.Revalidate();
    EXPECT_EQ(Errors.Count(LogLevel::Error, LinkRule::NoApertures), 2u);
}

TEST_F(StandaloneLevelLinkTest, ALinkAddedValidatesAndTheLastOneRemovedLeavesNoRecordOrClaim)
{
    World.Revalidate();
    EXPECT_TRUE(World.ValidationRecords().empty()) << "a level with no link has nothing to judge";

    const PlacedLink placed = PlacePair();
    const LinkId link = LinkKnownBy(placed.Link)->Id;
    EXPECT_EQ(World.ApertureClaims(placed.ApertureA).size(), 1u);
    EXPECT_EQ(World.ApertureClaims(placed.ApertureB).size(), 1u);
    EXPECT_TRUE(World.LinkEntity(link).IsValid());

    Stack.Undo();
    EXPECT_TRUE(Links().empty());
    EXPECT_TRUE(World.ApertureClaims(placed.ApertureA).empty());
    EXPECT_TRUE(World.ApertureClaims(placed.ApertureB).empty());
    EXPECT_FALSE(World.LinkEntity(link).IsValid());
    EXPECT_TRUE(World.ValidationRecords().empty());

    const EntityId bare = AddBareLink();
    World.Revalidate();
    EXPECT_TRUE(HasRule(World.ValidationRecords(), LinkRule::NoApertures));
    Scene().DestroyEntity(bare);
    World.Revalidate();
    EXPECT_TRUE(World.ValidationRecords().empty());
}

TEST_F(StandaloneLevelLinkTest, OneZoneHoldsNoDemandLinkWhetherALevelOrAWorld)
{
    EXPECT_TRUE(HoldsOneZone(World.Manifest()));
    World.NewWorld("Links");
    EXPECT_TRUE(HoldsOneZone(World.Manifest())) << "a world of one zone has no more to join than a level";
    WorldLink demand;
    demand.Id = World.MintLinkId();
    demand.ZoneA = demand.ZoneB = World.Manifest().Zones.front().Id;
    EditorScene& worldScene = World.WorldSceneDocument().GetScene();
    worldScene.GetRegistry().Components.AddComponent(worldScene.CreateEntity(Vec3d::Zero()), demand);
    World.Revalidate();
    EXPECT_TRUE(HasRule(World.ValidationRecords(), LinkRule::NoApertures));

    World.AddZone(World.Manifest().Graphs.front().Id, "Second");
    EXPECT_FALSE(HoldsOneZone(World.Manifest()));
    demand.ZoneB = World.Manifest().Zones.back().Id;
    *worldScene.GetRegistry().Components.TryGet<WorldLink>(worldScene.GetAllEntities().front()) = demand;
    World.Revalidate();
    EXPECT_FALSE(HasRule(World.ValidationRecords(), LinkRule::NoApertures)) << "two zones can stream together";
}

TEST_F(StandaloneLevelLinkTest, AWorldScenesLinksNameZonesThatAreNotThisLevels)
{
    Folder = FreshFolder("sencha_standalone_link_world_scene");
    const std::filesystem::path scene = Folder / "portal_demo_world.sscene";
    std::filesystem::copy_file(std::filesystem::path(SENCHA_REPO_ROOT) / "templates/fps/assets/levels/portal_demo_world.sscene",
                               scene);
    ASSERT_TRUE(World.Load(scene.string()));
    EXPECT_FALSE(World.IsWorld());
    const auto record = std::ranges::find(World.ValidationRecords(), LinkRule::ZoneUnknown, &ContentRiskRecord::RuleId);
    ASSERT_NE(record, World.ValidationRecords().end());
    EXPECT_NE(record->Message.find(".sworld"), std::string::npos) << record->Message;
}

class StandaloneLevelProblemTest : public WorkspaceTest
{
protected:
    void SetUp() override { Workspace.World.New(); }

    void TearDown() override
    {
        std::error_code ignored;
        if (!Folder.empty())
            std::filesystem::remove_all(Folder, ignored);
    }

    std::filesystem::path Folder;
    PartitionOutline Outline{ Workspace };
};

TEST_F(StandaloneLevelProblemTest, ALinkProblemRevealsTheLink)
{
    WorldLink bare;
    bare.Id = Workspace.World.MintLinkId();
    const EntityId entity = Scene().CreateEntity(Vec3d::Zero());
    Scene().GetRegistry().Components.AddComponent(entity, bare);
    Workspace.World.Revalidate();

    const std::vector<Problem> problems = Outline.Problems({});
    const std::string expected = LevelLocationKey(Scene().PersistentIdOf(entity));
    const auto found = std::ranges::find(problems, expected, &Problem::Location);
    ASSERT_NE(found, problems.end()) << "a level's link problem says where the link is";
    Workspace.Selection.ClearSelection();
    ASSERT_TRUE(Outline.Reveal(found->Location));
    EXPECT_EQ(Workspace.Selection.GetPrimarySelection().Entity, entity);
}

TEST_F(StandaloneLevelProblemTest, NewAndLoadLeaveNothingToUndoIntoTheOldDocument)
{
    Folder = FreshFolder("sencha_standalone_link_undo");
    const std::filesystem::path file = Folder / "saved.sscene";
    ASSERT_TRUE(Workspace.World.SaveAs(file.string()));

    const auto placePair = [&] {
        PlacedLink placed = MakePlaceLinkCommand(Workspace.World, { kSceneLevelZone, Transform3f::Identity(), Vec2d{ 1.0f, 2.0f } },
                                                 { kSceneLevelZone, Transform3f::Identity(), Vec2d{ 1.0f, 2.0f } },
                                                 WorldLink{}, &Workspace.Selection);
        EXPECT_NE(placed.Command, nullptr);
        Workspace.Commands.Execute(std::move(placed.Command));
    };

    placePair();
    ASSERT_TRUE(Workspace.Commands.CanUndo());
    Workspace.World.New();
    EXPECT_FALSE(Workspace.Commands.CanUndo());
    EXPECT_EQ(Scene().GetEntityCount(), 0u);

    placePair();
    ASSERT_TRUE(Workspace.Commands.CanUndo());
    ASSERT_TRUE(Workspace.World.Load(file.string()));
    EXPECT_FALSE(Workspace.Commands.CanUndo());
    EXPECT_EQ(Scene().GetEntityCount(), 0u) << "the file as saved, none of the edits";
}

TEST_F(StandaloneLevelProblemTest, AWorldsLinkProblemFocusesTheWorldSceneAndSelectsTheLink)
{
    Workspace.World.NewWorld("Links");
    EditorScene& worldScene = Workspace.World.WorldSceneDocument().GetScene();
    WorldLink broken;
    broken.Id = Workspace.World.MintLinkId();
    broken.ZoneA = Workspace.World.Manifest().Zones.front().Id;
    broken.ZoneB = ZoneId{ 999 };
    const EntityId entity = worldScene.CreateEntity(Vec3d::Zero());
    worldScene.GetRegistry().Components.AddComponent(entity, broken);
    Workspace.World.Revalidate();

    const std::vector<Problem> problems = Outline.Problems({});
    const auto found =
        std::ranges::find(problems, LevelLocationKey(worldScene.PersistentIdOf(entity)), &Problem::Location);
    ASSERT_NE(found, problems.end());
    ASSERT_TRUE(Outline.Reveal(found->Location));
    EXPECT_TRUE(Workspace.World.IsWorldSceneFocused());
    EXPECT_EQ(Workspace.Selection.GetPrimarySelection().Entity, entity);
}
} // namespace
