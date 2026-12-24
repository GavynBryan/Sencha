// What Kyusu shows of who comes out of a link: the figures in the views, the sentence on its sheet and the advice
// among its problems (docs/zone/links.md, "Who arrives, and how they stand").

#include <gtest/gtest.h>

#include "authoring/EditorComponentAdapter.h"
#include "authoring/LinkEditorAdapters.h"
#include "commands/CommandStack.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/LinkArrival.h"
#include "document/LinkAuthoring.h"
#include "document/LinkCook.h"
#include "document/WorldDocument.h"
#include "document/commands/LinkPairCommands.h"
#include "properties/PropertyTree.h"
#include "selection/SelectionContext.h"
#include "selection/SelectionService.h"

#include <core/logging/LoggingProvider.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <zone/WorldConnectionComponents.h>
#include <zone/WorldLinkValidation.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace
{
constexpr float kNear = 1.0e-3f;
constexpr Vec2d kHalf{ 1.0f, 1.5f };
const Vec3d kAtA(-10.0f, 0.0f, 0.0f);
const Vec3d kAtB(10.0f, 0.0f, 0.0f);

Quatf Pitched(float degrees) { return Quatf::FromPitchYawRollDegrees({ degrees, 0.0f, 0.0f }); }
const Quatf kWall = Quatf::Identity();
const Quatf kFloor = Pitched(90.0f);
const Quatf kCeiling = Pitched(-90.0f);

const std::vector<std::string> kOnTheFloor{ "Whoever comes out stands on the floor." };
const std::vector<std::string> kOnAWall{ "Whoever comes out stands on a wall." };

// Two zones, both open, with one link between them.
class LinkArrivalDisplayTest : public ::testing::Test
{
protected:
    static void SetUpTestSuite() { RegisterDocumentSerializers(); }

    void SetUp() override
    {
        World.NewWorld("Arrivals");
        Room = World.Manifest().Zones[0].Id;
        Hall = World.AddZone(World.Manifest().Graphs[0].Id, "Hall");
        ASSERT_TRUE(World.LoadZone(Hall));
        ASSERT_TRUE(World.SetZoneBounds(Room, Aabb3d({ -20, -5, -10 }, { -1, 10, 10 })));
        ASSERT_TRUE(World.SetZoneBounds(Hall, Aabb3d({ 1, -5, -10 }, { 20, 10, 10 })));
        ASSERT_TRUE(World.FocusWorldScene());
        Stack.Clear();
    }

    void Join(const Quatf& a, const Quatf& b, LinkGravity gravity, std::uint32_t directions = DockDirectionBoth)
    {
        WorldLink settings;
        settings.Gravity = gravity;
        settings.Directions = directions;
        Placed = MakePlaceLinkCommand(World, { Room, Transform3f{ kAtA, a, Vec3d::One() }, kHalf },
                                      { Hall, Transform3f{ kAtB, b, Vec3d::One() }, kHalf }, settings, nullptr);
        Stack.Execute(std::move(Placed.Command));
    }

    [[nodiscard]] EditorDocument& ZoneDoc(ZoneId zone) { return *World.ZoneDocument(zone); }

    [[nodiscard]] WorldLink Link()
    {
        const EditorScene& scene = World.WorldSceneDocument().GetScene();
        return *scene.GetRegistry().Components.TryGet<WorldLink>(scene.EntityWithPersistentId(Placed.Link));
    }

    [[nodiscard]] ApertureFrame FrameOf(DockSide side)
    {
        const bool isA = side == DockSide::A;
        return *ApertureFrameOf(FindLinkEnd(World, isA ? Room : Hall, isA ? Placed.ApertureA : Placed.ApertureB));
    }

    ViewportAffordanceOutput Draw(const IEditorComponentAdapter& adapter, EditorDocument& document,
                                  PersistentEntityId id, bool selected)
    {
        document.GetScene().RefreshDerivedTransforms();
        const EntityId entity = document.GetScene().EntityWithPersistentId(id);
        const Transform3f* transform = document.GetScene().TryGetWorldTransform(entity);
        ViewportAffordanceOutput output;
        adapter.BuildViewport({ .World = World,
                                .Document = document,
                                .Scene = document.GetScene(),
                                .Commands = Stack,
                                .Entity = entity,
                                .Transform = transform != nullptr ? *transform : Transform3f::Identity(),
                                .Selected = selected },
                              output);
        return output;
    }

    ViewportAffordanceOutput DrawLink(bool selected = true)
    {
        return Draw(*MakeWorldLinkEditorAdapter(), World.WorldSceneDocument(), Placed.Link, selected);
    }

    ViewportAffordanceOutput DrawAperture(DockSide side, bool selected = true)
    {
        const bool isA = side == DockSide::A;
        return Draw(*MakeLinkApertureEditorAdapter(), ZoneDoc(isA ? Room : Hall),
                    isA ? Placed.ApertureA : Placed.ApertureB, selected);
    }

    // Whether the figure of somebody coming out of `end`, as everything stands now, is among what was drawn: the
    // arrow from their middle along their down, past their feet.
    [[nodiscard]] bool StandsOutside(const ViewportAffordanceOutput& drawn, DockSide end)
    {
        const std::optional<ExpectedArrival> arrival =
            ExpectedArrivalAt(Link(), { FrameOf(DockSide::A), FrameOf(DockSide::B) }, end, kDefaultCharacter);
        return arrival && std::ranges::any_of(drawn.Lines, [&](const EditorLineSegment& line) {
            const Vec3d along = line.B - line.A;
            const Vec3d up = arrival->Pose.Up();
            const float down = -along.Dot(up);
            return (line.A - arrival->Pose.Position).Magnitude() < kNear && down > CapsuleHalfHeight(kDefaultCharacter)
                && (along + up * down).Magnitude() < kNear;
        });
    }

    EditorComponentInspectorContext InspectLink()
    {
        EditorDocument& document = World.WorldSceneDocument();
        return { .World = World,
                 .Document = document,
                 .Scene = document.GetScene(),
                 .Selection = Selection,
                 .Commands = Stack,
                 .Entity = document.GetScene().EntityWithPersistentId(Placed.Link) };
    }

    // The sentences on the link's sheet, in order, straight after the Gravity row.
    std::vector<std::string> Sentences()
    {
        const std::vector<PropertyNode> sheet = MakeWorldLinkEditorAdapter()->InspectorNodes(InspectLink());
        const std::vector<PropertyNode>& rows = sheet.front().Children;
        auto row = std::ranges::find(rows, "gravity", &PropertyNode::Key);
        std::vector<std::string> sentences;
        while (++row != rows.end() && row->Key.starts_with("arrivals"))
            sentences.push_back(row->Value);
        return sentences;
    }

    std::size_t TiltingFloors()
    {
        return static_cast<std::size_t>(std::ranges::count(World.ValidationRecords(), LinkRule::ArrivesTilted,
                                                           &ContentRiskRecord::RuleId));
    }

    void CloseHall()
    {
        Folder = std::filesystem::temp_directory_path()
            / ("sencha_link_arrival_" + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
        std::filesystem::create_directories(Folder);
        ASSERT_TRUE(World.SaveWorldAs((Folder / "arrivals.sworld").string()));
        ASSERT_TRUE(World.UnloadZone(Hall));
    }

    void TearDown() override
    {
        std::error_code ignored;
        if (!Folder.empty())
            std::filesystem::remove_all(Folder, ignored);
    }

    LoggingProvider Logging;
    WorldDocument World{ Logging, WorldDocument::UserState::Ignored };
    SelectionContext Context;
    SelectionService Selection{ Context };
    CommandStack Stack;
    ZoneId Room;
    ZoneId Hall;
    PlacedLink Placed;
    std::filesystem::path Folder;
};
}

TEST_F(LinkArrivalDisplayTest, TheLinkOrEitherEndSelectedShowsAFigureOutsideBothEnds)
{
    Join(kWall, kFloor, LinkGravity::Carried);
    for (const DockSide end : { DockSide::A, DockSide::B })
    {
        EXPECT_TRUE(StandsOutside(DrawLink(), end));
        EXPECT_TRUE(StandsOutside(DrawAperture(DockSide::A), end));
        EXPECT_TRUE(StandsOutside(DrawAperture(DockSide::B), end));
        EXPECT_FALSE(StandsOutside(DrawLink(false), end)) << "nothing is selected";
        EXPECT_FALSE(StandsOutside(DrawAperture(DockSide::A, false), end));
    }
}

TEST_F(LinkArrivalDisplayTest, AFigureIsNeverPickedOrGrabbed)
{
    Join(kWall, kFloor, LinkGravity::Carried);
    EXPECT_EQ(DrawLink().PickProxies.size(), DrawLink(false).PickProxies.size());
    EXPECT_EQ(DrawAperture(DockSide::A).PickProxies.size(), DrawAperture(DockSide::A, false).PickProxies.size());
    EXPECT_TRUE(DrawLink().Rectangles.empty());
    EXPECT_TRUE(DrawLink().Markers.empty());
}

TEST_F(LinkArrivalDisplayTest, AOneWayLinkShowsOneFigure)
{
    Join(kWall, kWall, LinkGravity::Preserved, DockDirectionAToB);
    EXPECT_TRUE(StandsOutside(DrawLink(), DockSide::B));
    const std::size_t oneFigure = DrawLink().Lines.size() - DrawLink(false).Lines.size();
    EditorComponentInspectorContext context = InspectLink();
    ASSERT_EQ(MakeWorldLinkEditorAdapter()->SetInspectorValue(context, "directions", "Both"),
              PropertyEditResult::Applied);
    EXPECT_EQ(DrawLink().Lines.size() - DrawLink(false).Lines.size(), 2 * oneFigure);
}

TEST_F(LinkArrivalDisplayTest, NothingIsShownForAClosedZoneAnUnlinkedApertureOrALinkTheGameRefuses)
{
    Join(kWall, kWall, LinkGravity::Carried);
    EXPECT_EQ(Sentences().size(), 1u);

    EditorScene& room = ZoneDoc(Room).GetScene();
    const EntityId a = room.EntityWithPersistentId(Placed.ApertureA);
    room.SetComponent(a, LinkAperture{ Vec2d{ 3.0f, 3.0f } });
    World.Revalidate();
    EXPECT_EQ(DrawLink().Lines.size(), DrawLink(false).Lines.size()) << "its ends differ in size";
    EXPECT_TRUE(Sentences().empty());
    room.SetComponent(a, LinkAperture{ kHalf });
    World.Revalidate();
    EXPECT_GT(DrawLink().Lines.size(), DrawLink(false).Lines.size());

    CloseHall();
    EXPECT_EQ(DrawLink().Lines.size(), DrawLink(false).Lines.size()) << "an end's zone is closed";
    EXPECT_TRUE(Sentences().empty());

    Stack.Clear();
    EditorScene& scene = World.WorldSceneDocument().GetScene();
    WorldLink ofNothing = Link();
    ofNothing.EndpointA = {};
    ofNothing.EndpointB = {};
    scene.SetComponent(scene.EntityWithPersistentId(Placed.Link), ofNothing);
    World.Revalidate();
    EXPECT_EQ(DrawAperture(DockSide::A).Lines.size(), DrawAperture(DockSide::A, false).Lines.size())
        << "no link names the aperture";
    EXPECT_TRUE(Sentences().empty());
}

TEST_F(LinkArrivalDisplayTest, TheFigureFollowsADragItsCancelAndAnUndo)
{
    Join(kWall, kWall, LinkGravity::Carried);
    const ApertureFrame asPlaced = FrameOf(DockSide::A);
    auto drag = DrawAperture(DockSide::A).Rectangles.front().BeginEdit();
    drag->Preview({ .CenterOffset = { 0.5f, 0.0f }, .HalfExtents = { 1.5f, 1.5f } });
    ASSERT_FALSE(FrameOf(DockSide::A) == asPlaced);
    EXPECT_TRUE(StandsOutside(DrawAperture(DockSide::A), DockSide::A)) << "during the drag, with no step made";
    EXPECT_TRUE(StandsOutside(DrawLink(), DockSide::B));
    drag->Cancel();
    ASSERT_TRUE(FrameOf(DockSide::A) == asPlaced);
    EXPECT_TRUE(StandsOutside(DrawLink(), DockSide::A));

    Stack.Execute(MakeQuarterTurnApertureCommand(ZoneDoc(Hall), Placed.ApertureB));
    EXPECT_TRUE(StandsOutside(DrawLink(), DockSide::B));
    EXPECT_EQ(Sentences(), kOnAWall);
    Stack.Undo();
    EXPECT_TRUE(StandsOutside(DrawLink(), DockSide::B));
    EXPECT_EQ(Sentences(), kOnTheFloor);
}

TEST_F(LinkArrivalDisplayTest, ChangingWhatGravityDoesChangesTheFigureAndTheSentenceAtOnce)
{
    Join(kWall, kFloor, LinkGravity::Preserved);
    EXPECT_EQ(Sentences(), kOnTheFloor);
    EditorComponentInspectorContext context = InspectLink();
    ASSERT_EQ(MakeWorldLinkEditorAdapter()->SetInspectorValue(context, "gravity", "Turns with the doorway"),
              PropertyEditResult::Applied);
    EXPECT_EQ(Sentences(), kOnAWall);
    EXPECT_TRUE(StandsOutside(DrawLink(), DockSide::B));
    EXPECT_TRUE(StandsOutside(DrawAperture(DockSide::B), DockSide::B));
    Stack.Undo();
    EXPECT_EQ(Sentences(), kOnTheFloor);
    EXPECT_TRUE(StandsOutside(DrawAperture(DockSide::B), DockSide::B));
}

namespace
{
struct Told
{
    const char* Name;
    Quatf A;
    Quatf B;
    LinkGravity Gravity;
    std::uint32_t Directions;
    std::vector<std::string> Sentences;
    std::size_t Advice;
};

std::vector<Told> EveryKind()
{
    constexpr LinkGravity kPreserved = LinkGravity::Preserved;
    constexpr LinkGravity kCarried = LinkGravity::Carried;
    constexpr std::uint32_t kBoth = DockDirectionBoth;
    return {
        { "wall to wall, preserved", kWall, kWall, kPreserved, kBoth, kOnTheFloor, 0 },
        { "wall to wall, carried", kWall, kWall, kCarried, kBoth, kOnTheFloor, 0 },
        { "wall to floor, preserved", kWall, kFloor, kPreserved, kBoth, kOnTheFloor, 0 },
        { "wall to floor, carried", kWall, kFloor, kCarried, kBoth, kOnAWall, 1 },
        { "floor to wall, carried", kFloor, kWall, kCarried, kBoth, kOnAWall, 1 },
        { "wall to floor, carried, one way", kWall, kFloor, kCarried, DockDirectionAToB, kOnAWall, 0 },
        { "floor to wall, carried, one way", kFloor, kWall, kCarried, DockDirectionAToB, kOnAWall, 0 },
        { "floor to floor, preserved", kFloor, kFloor, kPreserved, kBoth, kOnTheFloor, 0 },
        { "floor to floor, carried", kFloor, kFloor, kCarried, kBoth,
          { "Whoever comes out stands on the ceiling." }, 2 },
        { "floor to ceiling, preserved", kFloor, kCeiling, kPreserved, kBoth, kOnTheFloor, 0 },
        { "floor to ceiling, carried", kFloor, kCeiling, kCarried, kBoth, kOnTheFloor, 0 },
        { "floor to ceiling a degree off, carried", kFloor, Pitched(-89.0f), kCarried, kBoth, kOnTheFloor, 0 },
        { "floor a degree off to ceiling, carried", Pitched(89.0f), kCeiling, kCarried, kBoth, kOnTheFloor, 0 },
        { "wall to ceiling, preserved", kWall, kCeiling, kPreserved, kBoth, kOnTheFloor, 0 },
        { "wall to ceiling, carried", kWall, kCeiling, kCarried, kBoth,
          { "Whoever comes out of end A stands on the floor.", "Whoever comes out of end B stands on a wall." }, 0 },
        { "ceiling to wall, carried, one way", kCeiling, kWall, kCarried, DockDirectionAToB, kOnTheFloor, 0 },
        { "slope to wall, preserved", Pitched(40.0f), kWall, kPreserved, kBoth, kOnTheFloor, 0 },
        { "slope to wall, carried", Pitched(40.0f), kWall, kCarried, kBoth,
          { "Whoever comes out stands on a slope." }, 0 },
        { "slope of 50 to wall, carried", Pitched(50.0f), kWall, kCarried, kBoth,
          { "Whoever comes out stands on a slope." }, 1 },
        { "floor to ceiling nine degrees off, carried", kFloor, Pitched(-81.0f), kCarried, kBoth, kOnTheFloor, 0 },
        { "floor to ceiling eleven degrees off, carried", kFloor, Pitched(-79.0f), kCarried, kBoth,
          { "Whoever comes out stands on a slope." }, 1 },
        { "wall to rolled wall, carried", kWall, Quatf::FromPitchYawRollDegrees({ 0.0f, 0.0f, 90.0f }), kCarried, kBoth,
          kOnAWall, 0 },
    };
}
}

TEST_F(LinkArrivalDisplayTest, TheSheetSaysWhatTheyStandOnAndAdvisesAgainstAFloorThatTilts)
{
    for (const Told& told : EveryKind())
    {
        SCOPED_TRACE(told.Name);
        Join(told.A, told.B, told.Gravity, told.Directions);
        const std::vector<std::string> sentences = Sentences();
        EXPECT_EQ(sentences, told.Sentences);
        for (const std::string& sentence : sentences)
            EXPECT_TRUE(std::ranges::none_of(sentence, [](unsigned char c) { return std::isdigit(c) != 0; }));
        EXPECT_EQ(TiltingFloors(), told.Advice);
        EXPECT_EQ(StateOfLink(Link(), World.ValidationRecords()), AuthoredLinkState::Linked) << "advice is no error";
        Stack.Undo();
    }
}

TEST_F(LinkArrivalDisplayTest, TheAdviceIsAmongTheLinksOtherNotes)
{
    Join(kWall, kFloor, LinkGravity::Carried);
    const std::vector<PropertyNode> sheet = MakeWorldLinkEditorAdapter()->InspectorNodes(InspectLink());
    const auto warning = std::ranges::find_if(sheet.front().Children, [](const PropertyNode& row) {
        return row.Descriptor.Label == "Warning" && row.Value.find("one direction") != std::string::npos;
    });
    ASSERT_NE(warning, sheet.front().Children.end());
    EXPECT_NE(warning->Value.find("end B lies in a floor"), std::string::npos);
    EXPECT_NE(warning->Value.find("comes out standing on a wall"), std::string::npos);
}
