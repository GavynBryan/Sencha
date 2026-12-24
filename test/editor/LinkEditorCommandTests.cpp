// Authoring a spatial link in Kyusu: making a pair, editing it from either
// sheet, and copying, deleting and moving it, each one undo step across the
// world scene and the zones that hold its apertures.

#include <gtest/gtest.h>

#include "authoring/ComponentPropertySource.h"
#include "authoring/EditorComponentAdapter.h"
#include "authoring/EntityReferences.h"
#include "authoring/LinkEditorAdapters.h"
#include "authoring/WorldDockEditorAdapter.h"
#include "brush/BrushMesh.h"
#include "commands/CommandStack.h"
#include "document/DocumentSerialization.h"
#include "document/EditorEntityRecipe.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/EntityBranches.h"
#include "document/EntityNameComponent.h"
#include "document/LinkAuthoring.h"
#include "document/PlacedAcousticLinks.h"
#include "document/WorldDocument.h"
#include "document/commands/DeleteEntityCommand.h"
#include "document/commands/DuplicateEntitiesCommand.h"
#include "document/commands/LinkPairCommands.h"
#include "document/commands/MoveEntitiesToZoneCommand.h"
#include "document/commands/PlaceEntityCommand.h"
#include "operations/EditorOperations.h"
#include "operations/LevelOperations.h"
#include "operations/LevelTarget.h"
#include "operations/WorldQueries.h"
#include "presenters/PropertySheet.h"
#include "properties/PropertyTree.h"
#include "selection/SelectionContext.h"
#include "selection/SelectionService.h"

#include <core/json/JsonParser.h>
#include <core/json/JsonStringify.h>
#include <core/logging/LoggingProvider.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <zone/WorldConnectionComponents.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace
{
constexpr float kNear = 1.0e-4f;

bool Has(const std::vector<std::string>& values, std::string_view value)
{
    return std::ranges::find(values, value) != values.end();
}

// Two zones side by side and a third beyond, all open, the world scene focused.
class LinkEditorCommandTest : public ::testing::Test
{
protected:
    static void SetUpTestSuite() { RegisterDocumentSerializers(); }

    void SetUp() override
    {
        World.NewWorld("Links");
        Room = World.Manifest().Zones[0].Id;
        const GraphId graph = World.Manifest().Graphs[0].Id;
        Hall = World.AddZone(graph, "Hall");
        Cellar = World.AddZone(graph, "Cellar");
        ASSERT_TRUE(World.LoadZone(Hall));
        ASSERT_TRUE(World.LoadZone(Cellar));
        ASSERT_TRUE(World.SetZoneBounds(Room, Aabb3d({ -20, -5, -10 }, { -1, 10, 10 })));
        ASSERT_TRUE(World.SetZoneBounds(Hall, Aabb3d({ 1, -5, -10 }, { 20, 10, 10 })));
        ASSERT_TRUE(World.SetZoneBounds(Cellar, Aabb3d({ -20, -30, -10 }, { 20, -10, 10 })));
        ASSERT_TRUE(World.FocusWorldScene());
        Stack.Clear();
    }

    // The workspace clears the history on every focus change; this fixture has no workspace.
    void Focus(ZoneId zone)
    {
        ASSERT_TRUE(World.SetFocusZone(zone));
        Stack.Clear();
    }

    [[nodiscard]] EditorDocument& Zone(ZoneId zone) { return *World.ZoneDocument(zone); }
    [[nodiscard]] EditorDocument& WorldScene() { return World.WorldSceneDocument(); }

    static LinkApertureSite Site(ZoneId zone, Vec3d at, Vec2d halfExtents = { 1.0f, 2.0f })
    {
        Transform3f frame = Transform3f::Identity();
        frame.Position = at;
        return { zone, frame, halfExtents };
    }

    PlacedLink PlacePair(std::uint32_t directions = DockDirectionBoth)
    {
        WorldLink settings;
        settings.Directions = directions;
        PlacedLink placed = MakePlaceLinkCommand(World, Site(Room, { -10, 2, 0 }), Site(Hall, { 10, 2, 0 }),
                                                 settings, &Selection);
        EXPECT_NE(placed.Command, nullptr);
        Stack.Execute(std::move(placed.Command));
        return placed;
    }

    [[nodiscard]] std::vector<const WorldLink*> Links()
    {
        std::vector<const WorldLink*> links;
        const EditorScene& scene = WorldScene().GetScene();
        for (const EntityId entity : scene.GetAllEntities())
            if (const WorldLink* link = scene.GetRegistry().Components.TryGet<WorldLink>(entity))
                links.push_back(link);
        return links;
    }

    [[nodiscard]] const WorldLink* LinkKnownBy(PersistentEntityId id)
    {
        const EditorScene& scene = WorldScene().GetScene();
        const EntityId entity = scene.EntityWithPersistentId(id);
        return entity.IsValid() ? scene.GetRegistry().Components.TryGet<WorldLink>(entity) : nullptr;
    }

    [[nodiscard]] EntityId EntityIn(ZoneId zone, PersistentEntityId id) { return Zone(zone).GetScene().EntityWithPersistentId(id); }

    [[nodiscard]] const LinkAperture* ApertureIn(ZoneId zone, PersistentEntityId id)
    {
        const EntityId entity = EntityIn(zone, id);
        return entity.IsValid() ? Zone(zone).GetScene().GetRegistry().Components.TryGet<LinkAperture>(entity)
                                : nullptr;
    }

    [[nodiscard]] Transform3f FrameIn(ZoneId zone, PersistentEntityId id)
    {
        return *Zone(zone).GetScene().TryGetWorldTransform(EntityIn(zone, id));
    }

    [[nodiscard]] std::size_t AperturesIn(ZoneId zone)
    {
        std::size_t count = 0;
        const EditorScene& scene = Zone(zone).GetScene();
        for (const EntityId entity : scene.GetAllEntities())
            count += scene.GetRegistry().Components.HasComponent<LinkAperture>(entity) ? 1 : 0;
        return count;
    }

    [[nodiscard]] std::vector<std::string> LinkRules(LinkId link) const
    {
        std::vector<std::string> rules;
        for (const ContentRiskRecord& record : World.ValidationRecords())
            if (record.Kind == ContentRiskSourceKind::Link && record.SourceId == link.Value)
                rules.push_back(record.RuleId);
        return rules;
    }

    EditorComponentInspectorContext Inspect(EditorDocument& document, EntityId entity)
    {
        return { .World = World,
                 .Document = document,
                 .Scene = document.GetScene(),
                 .Selection = Selection,
                 .Commands = Stack,
                 .Entity = entity };
    }

    EditorComponentInspectorContext InspectLink(PersistentEntityId link)
    {
        return Inspect(WorldScene(), WorldScene().GetScene().EntityWithPersistentId(link));
    }

    // A thin box standing on the floor at x = `x`, whose faces looking along X
    // are `width` across and `height` tall.
    EntityId AddWall(ZoneId zone, float x, float width, float height)
    {
        EditorScene& scene = Zone(zone).GetScene();
        const EntityId entity = scene.CreateBrush({ x, 0.5f * height, 0 }, { 0.25f, 0.5f * height, 0.5f * width });
        scene.RefreshDerivedTransforms();
        return entity;
    }

    // A slab whose top is `width` along X and `depth` along Z, at the height of `middle`.
    EntityId AddFloor(ZoneId zone, Vec3d middle, float width, float depth)
    {
        EditorScene& scene = Zone(zone).GetScene();
        const EntityId entity =
            scene.CreateBrush(middle - Vec3d{ 0, 0.25f, 0 }, { 0.5f * width, 0.25f, 0.5f * depth });
        scene.RefreshDerivedTransforms();
        return entity;
    }

    // The face of `entity`'s brush looking along `direction`, an axis of the brush.
    LinkFace FaceLooking(ZoneId zone, EntityId entity, Vec3d direction)
    {
        const EditorScene& scene = Zone(zone).GetScene();
        const BrushMesh& mesh = *scene.TryGetBrushMesh(entity);
        for (std::uint32_t f = 0; f < mesh.Faces.size(); ++f)
            if (BrushComputeFaceNormal(mesh, mesh.Faces[f]).Dot(direction) > 0.9f)
                return *LinkFaceOf(scene, entity, f, {});
        ADD_FAILURE() << "no face looks that way";
        return {};
    }

    EntityId AddLooseAperture(ZoneId zone, Vec3d at)
    {
        EditorScene& scene = Zone(zone).GetScene();
        const EntityId entity = scene.CreateEntity(at);
        scene.GetRegistry().Components.AddComponent(entity, LinkAperture{ Vec2d{ 1.0f, 2.0f } });
        scene.RefreshDerivedTransforms();
        return entity;
    }

    // Where the link carries a point entering end A, as the open documents place both ends.
    Vec3d Carried(const WorldLink& link, Vec3d point)
    {
        const ApertureFrame a = MakeApertureFrame(FrameIn(link.ZoneA, link.EndpointA.Target),
                                                  ApertureIn(link.ZoneA, link.EndpointA.Target)->HalfExtents);
        const ApertureFrame b = MakeApertureFrame(FrameIn(link.ZoneB, link.EndpointB.Target),
                                                  ApertureIn(link.ZoneB, link.EndpointB.Target)->HalfExtents);
        return ApertureMapping(a, b).TransformPoint(point);
    }

    void Select(EditorDocument& document, EntityId entity)
    {
        Selection.SetSelection(
            { SelectableRef::EntitySelection(document.GetScene().GetRegistry().Id, entity) });
    }

    // The selection's sheet with every group opened.
    [[nodiscard]] static std::vector<UiRow> PresentOpen(PropertySheet& sheet, std::span<const PropertySection> sections)
    {
        std::vector<UiRow> rows = sheet.Present(sections);
        for (std::size_t row = 0; row < rows.size(); ++row)
            if (rows[row].Value == "closed")
            {
                sheet.Fold(row);
                rows = sheet.Present(sections);
            }
        return rows;
    }

    // The row of the selection's sheet whose adapter property is `key`.
    [[nodiscard]] static std::optional<std::size_t> RowOf(std::span<const UiRow> rows, std::string_view key)
    {
        const auto found = std::ranges::find_if(rows, [&](const UiRow& row) { return row.Key.ends_with(key); });
        return found != rows.end() ? std::optional<std::size_t>(found - rows.begin()) : std::nullopt;
    }

    LoggingProvider Logging;
    WorldDocument World{ Logging, WorldDocument::UserState::Ignored };
    SelectionContext Context;
    SelectionService Selection{ Context };
    CommandStack Stack;
    ZoneId Room;
    ZoneId Hall;
    ZoneId Cellar;
};

TEST_F(LinkEditorCommandTest, MakingAPairIsOneStepAcrossThreeDocuments)
{
    const PlacedLink placed = PlacePair(DockDirectionAToB);

    const WorldLink* link = LinkKnownBy(placed.Link);
    ASSERT_NE(link, nullptr);
    EXPECT_EQ(link->EndpointA.Target, placed.ApertureA);
    EXPECT_EQ(link->EndpointB.Target, placed.ApertureB);
    EXPECT_EQ(link->ZoneA, Room);
    EXPECT_EQ(link->ZoneB, Hall);
    EXPECT_EQ(link->Directions, DockDirectionAToB);
    ASSERT_NE(ApertureIn(Room, placed.ApertureA), nullptr);
    ASSERT_NE(ApertureIn(Hall, placed.ApertureB), nullptr);
    EXPECT_TRUE(LinkRules(link->Id).empty()) << "a fresh pair validates";
    EXPECT_EQ(StateOfLink(*link, World.ValidationRecords()), AuthoredLinkState::Linked);
    ASSERT_EQ(Selection.GetSelection().size(), 1u);
    EXPECT_EQ(Selection.GetPrimarySelection().Entity, WorldScene().GetScene().EntityWithPersistentId(placed.Link));
    EXPECT_TRUE(World.IsWorldSceneFocused());

    Stack.Undo();
    EXPECT_FALSE(Stack.CanUndo()) << "one step";
    EXPECT_TRUE(Links().empty());
    EXPECT_EQ(AperturesIn(Room), 0u);
    EXPECT_EQ(AperturesIn(Hall), 0u);

    Stack.Redo();
    link = LinkKnownBy(placed.Link);
    ASSERT_NE(link, nullptr) << "a redo brings back the same identities";
    EXPECT_NE(ApertureIn(Room, placed.ApertureA), nullptr);
    EXPECT_NE(ApertureIn(Hall, placed.ApertureB), nullptr);
    EXPECT_TRUE(LinkRules(link->Id).empty());
}

TEST_F(LinkEditorCommandTest, ASameZonePairNamesItsTwoAperturesApart)
{
    PlacedLink placed =
        MakePlaceLinkCommand(World, Site(Room, { -15, 2, 0 }), Site(Room, { -5, 2, 0 }), WorldLink{}, nullptr);
    Stack.Execute(std::move(placed.Command));
    const EditorScene& scene = Zone(Room).GetScene();
    const EntityId a = scene.EntityWithPersistentId(placed.ApertureA);
    const EntityId b = scene.EntityWithPersistentId(placed.ApertureB);
    ASSERT_TRUE(a.IsValid() && b.IsValid());
    EXPECT_NE(scene.GetRegistry().Components.TryGet<EntityNameComponent>(a)->Value.View(),
              scene.GetRegistry().Components.TryGet<EntityNameComponent>(b)->Value.View());
    EXPECT_TRUE(LinkRules(LinkKnownBy(placed.Link)->Id).empty()) << "a link may join one zone to itself";
}

TEST_F(LinkEditorCommandTest, SoundPassesAWorldScenesLinkWithinTheZoneInFocus)
{
    Stack.Execute(MakePlaceLinkCommand(World, Site(Room, { -10, 2, 0 }), Site(Room, { -4, 2, 0 }), WorldLink{},
                                       &Selection).Command);
    PlacePair();
    World.Revalidate();
    Focus(Room);
    EXPECT_EQ(LinksWithinFocus(World, Room).size(), 1u) << "not the one that leads to the hall";
    Focus(Hall);
    EXPECT_TRUE(LinksWithinFocus(World, Hall).empty());
}

TEST_F(LinkEditorCommandTest, SwappingTurnsEndsZonesAndDirectionsTogether)
{
    const PlacedLink placed = PlacePair(DockDirectionAToB);
    const std::unique_ptr<IEditorComponentAdapter> adapter = MakeWorldLinkEditorAdapter();
    EditorComponentInspectorContext context = InspectLink(placed.Link);
    ASSERT_EQ(adapter->ActInspector(context, "link", "swap", {}), PropertyEditResult::Applied);

    const WorldLink* link = LinkKnownBy(placed.Link);
    EXPECT_EQ(link->EndpointA.Target, placed.ApertureB);
    EXPECT_EQ(link->EndpointB.Target, placed.ApertureA);
    EXPECT_EQ(link->ZoneA, Hall);
    EXPECT_EQ(link->ZoneB, Room);
    EXPECT_EQ(link->Directions, DockDirectionBToA);
    EXPECT_TRUE(LinkRules(link->Id).empty());

    Stack.Undo();
    link = LinkKnownBy(placed.Link);
    EXPECT_EQ(link->EndpointA.Target, placed.ApertureA);
    EXPECT_EQ(link->ZoneA, Room);
    EXPECT_EQ(link->Directions, DockDirectionAToB);
    Stack.Redo();
    EXPECT_EQ(LinkKnownBy(placed.Link)->EndpointA.Target, placed.ApertureB);
    Stack.Undo();
    Stack.Undo();
    EXPECT_FALSE(Stack.CanUndo()) << "the swap was one step on top of the pair";
}

TEST_F(LinkEditorCommandTest, ResizingOneApertureResizesItsPartnerAndKeepsTheMapping)
{
    const PlacedLink placed = PlacePair();
    const WorldLink link = *LinkKnownBy(placed.Link);
    const Vec3d unmoved{ -10.5f, 0.5f, 0.0f };
    const Vec3d carriedBefore = Carried(link, unmoved);

    std::vector<ApertureEdit> edits = LinkedApertures(World, Zone(Room), placed.ApertureA);
    ASSERT_EQ(edits.size(), 2u) << "the aperture and the one at its other end";
    ResizeLinkedApertures(edits, Vec2d{ 0.5f, 0.0f }, Vec2d{ 1.5f, 2.0f });
    Stack.Execute(MakeSetAperturesCommand(std::move(edits)));

    EXPECT_EQ(ApertureIn(Room, placed.ApertureA)->HalfExtents, (Vec2d{ 1.5f, 2.0f }));
    EXPECT_EQ(ApertureIn(Hall, placed.ApertureB)->HalfExtents, (Vec2d{ 1.5f, 2.0f }));
    EXPECT_NEAR(FrameIn(Room, placed.ApertureA).Position.X, -9.5f, kNear) << "the dragged edge moved, the other stayed";
    const Vec3d carriedAfter = Carried(link, unmoved);
    EXPECT_NEAR((carriedAfter - carriedBefore).Magnitude(), 0.0f, kNear) << "what lies beyond is where it was";
    EXPECT_TRUE(LinkRules(link.Id).empty());

    Stack.Undo();
    EXPECT_EQ(ApertureIn(Room, placed.ApertureA)->HalfExtents, (Vec2d{ 1.0f, 2.0f }));
    EXPECT_EQ(ApertureIn(Hall, placed.ApertureB)->HalfExtents, (Vec2d{ 1.0f, 2.0f }));
    EXPECT_NEAR(FrameIn(Room, placed.ApertureA).Position.X, -10.0f, kNear);
    EXPECT_NEAR(FrameIn(Hall, placed.ApertureB).Position.X, 10.0f, kNear);
    Stack.Redo();
    EXPECT_EQ(ApertureIn(Hall, placed.ApertureB)->HalfExtents, (Vec2d{ 1.5f, 2.0f }));
    Stack.Undo();
    Stack.Undo();
    EXPECT_FALSE(Stack.CanUndo());
}

TEST_F(LinkEditorCommandTest, TheRectangleHandlePreviewsBothEndsAndCommitsOnce)
{
    const PlacedLink placed = PlacePair();
    Focus(Room);
    const EntityId aperture = EntityIn(Room, placed.ApertureA);
    const std::unique_ptr<IEditorComponentAdapter> adapter = MakeLinkApertureEditorAdapter();
    ViewportAffordanceOutput output;
    adapter->BuildViewport({ .World = World,
                             .Document = Zone(Room),
                             .Scene = Zone(Room).GetScene(),
                             .Commands = Stack,
                             .Entity = aperture,
                             .Transform = FrameIn(Room, placed.ApertureA),
                             .Selected = true },
                           output);
    ASSERT_EQ(output.Rectangles.size(), 1u);
    auto transaction = output.Rectangles.front().BeginEdit();
    transaction->Preview({ .CenterOffset = { 0.0f, 0.25f }, .HalfExtents = { 1.0f, 2.25f } });
    EXPECT_EQ(ApertureIn(Hall, placed.ApertureB)->HalfExtents, (Vec2d{ 1.0f, 2.25f })) << "the partner previews";
    EXPECT_FALSE(Stack.CanUndo()) << "a preview is no step";

    transaction->Cancel();
    EXPECT_EQ(ApertureIn(Hall, placed.ApertureB)->HalfExtents, (Vec2d{ 1.0f, 2.0f }));

    transaction = output.Rectangles.front().BeginEdit();
    transaction->Preview({ .CenterOffset = { 0.0f, 0.25f }, .HalfExtents = { 1.0f, 2.25f } });
    transaction->Commit({ .CenterOffset = { 0.0f, 0.5f }, .HalfExtents = { 1.0f, 2.5f } });
    EXPECT_EQ(ApertureIn(Room, placed.ApertureA)->HalfExtents, (Vec2d{ 1.0f, 2.5f }));
    EXPECT_EQ(ApertureIn(Hall, placed.ApertureB)->HalfExtents, (Vec2d{ 1.0f, 2.5f }));
    EXPECT_NEAR(FrameIn(Hall, placed.ApertureB).Position.Y, 2.5f, kNear) << "both floors stay where they were";
    Stack.Undo();
    EXPECT_EQ(ApertureIn(Hall, placed.ApertureB)->HalfExtents, (Vec2d{ 1.0f, 2.0f }));
    EXPECT_FALSE(Stack.CanUndo());
}

TEST_F(LinkEditorCommandTest, ResizingFromTheSheetOpensAClosedPartnerZone)
{
    const PlacedLink placed = PlacePair();
    ASSERT_TRUE(World.SetFocusZone(Room));
    const std::filesystem::path root = std::filesystem::temp_directory_path()
        / ("sencha_link_resize_" + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
    std::filesystem::create_directories(root);
    ASSERT_TRUE(World.SaveWorldAs((root / "links.sworld").string()));
    ASSERT_TRUE(World.UnloadZone(Hall));

    const std::unique_ptr<IEditorComponentAdapter> adapter = MakeLinkApertureEditorAdapter();
    EditorComponentInspectorContext context = Inspect(Zone(Room), EntityIn(Room, placed.ApertureA));
    ASSERT_EQ(adapter->SetInspectorValue(context, "half_extents", "0.75, 1.5"), PropertyEditResult::Applied);
    ASSERT_TRUE(World.IsZoneOpen(Hall));
    EXPECT_EQ(ApertureIn(Hall, placed.ApertureB)->HalfExtents, (Vec2d{ 0.75f, 1.5f }));
    std::error_code ignored;
    std::filesystem::remove_all(root, ignored);
}

TEST_F(LinkEditorCommandTest, AHeightTypedOnTheSheetKeepsBothBottomEdges)
{
    const PlacedLink placed = PlacePair();
    const std::unique_ptr<IEditorComponentAdapter> adapter = MakeLinkApertureEditorAdapter();
    EditorComponentInspectorContext context = Inspect(Zone(Room), EntityIn(Room, placed.ApertureA));
    ASSERT_EQ(adapter->SetInspectorValue(context, "half_extents", "1, 1.5"), PropertyEditResult::Applied);
    EXPECT_NEAR(FrameIn(Room, placed.ApertureA).Position.Y - 1.5f, 0.0f, kNear) << "the bottom stays at 0";
    EXPECT_NEAR(FrameIn(Hall, placed.ApertureB).Position.Y - 1.5f, 0.0f, kNear);
    EXPECT_EQ(ApertureIn(Hall, placed.ApertureB)->HalfExtents, (Vec2d{ 1.0f, 1.5f }));
}

TEST_F(LinkEditorCommandTest, UnloadingThePartnerZoneLetsALiveDragCancelIntoIt)
{
    const PlacedLink placed = PlacePair();
    Focus(Room);
    const std::filesystem::path root = std::filesystem::temp_directory_path()
        / ("sencha_link_unload_" + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
    std::filesystem::create_directories(root);
    ASSERT_TRUE(World.SaveWorldAs((root / "links.sworld").string()));

    ViewportAffordanceOutput output;
    MakeLinkApertureEditorAdapter()->BuildViewport({ .World = World,
                                                     .Document = Zone(Room),
                                                     .Scene = Zone(Room).GetScene(),
                                                     .Commands = Stack,
                                                     .Entity = EntityIn(Room, placed.ApertureA),
                                                     .Transform = FrameIn(Room, placed.ApertureA),
                                                     .Selected = true },
                                                   output);
    ASSERT_EQ(output.Rectangles.size(), 1u);
    auto transaction = output.Rectangles.front().BeginEdit();
    transaction->Preview({ .CenterOffset = { 0.0f, 0.25f }, .HalfExtents = { 1.0f, 2.25f } });
    bool partnerAlive = false;
    World.OnZoneUnloaded = [&](ZoneId zone) {
        partnerAlive = World.ZoneDocument(zone) != nullptr;
        transaction->Cancel();
    };
    ASSERT_TRUE(World.UnloadZone(Hall));
    EXPECT_TRUE(partnerAlive) << "the observer runs before the document goes";
    EXPECT_EQ(ApertureIn(Room, placed.ApertureA)->HalfExtents, (Vec2d{ 1.0f, 2.0f }));
    World.OnZoneUnloaded = {};
    std::error_code ignored;
    std::filesystem::remove_all(root, ignored);
}

TEST_F(LinkEditorCommandTest, DuplicatingAPairMakesFreshIdentitiesAndAFreshLinkId)
{
    const PlacedLink placed = PlacePair();
    const LinkId original = LinkKnownBy(placed.Link)->Id;
    Stack.Execute(MakeDuplicateLinkPairCommand(World, placed.Link, Selection));

    const std::vector<const WorldLink*> links = Links();
    ASSERT_EQ(links.size(), 2u);
    const WorldLink* copy = links[0]->Id == original ? links[1] : links[0];
    EXPECT_NE(copy->Id, original);
    EXPECT_NE(copy->EndpointA.Target, placed.ApertureA);
    EXPECT_NE(copy->EndpointB.Target, placed.ApertureB);
    EXPECT_EQ(copy->ZoneA, Room);
    EXPECT_EQ(copy->ZoneB, Hall);
    ASSERT_NE(ApertureIn(Room, copy->EndpointA.Target), nullptr);
    ASSERT_NE(ApertureIn(Hall, copy->EndpointB.Target), nullptr);
    EXPECT_TRUE(LinkRules(copy->Id).empty());
    EXPECT_TRUE(LinkRules(original).empty()) << "no aperture is claimed twice";
    const SelectableRef selected = Selection.GetPrimarySelection();
    EXPECT_EQ(selected.Registry, WorldScene().GetRegistry().Id) << "with the world scene focused";
    EXPECT_EQ(selected.Entity, WorldScene().GetScene().EntityWithPersistentId(
                                   WorldScene().GetScene().PersistentIdOf(selected.Entity)));
    ASSERT_NE(WorldScene().GetScene().GetRegistry().Components.TryGet<WorldLink>(selected.Entity), nullptr);
    EXPECT_EQ(WorldScene().GetScene().GetRegistry().Components.TryGet<WorldLink>(selected.Entity)->Id, copy->Id)
        << "the copied link is selected";
    const PersistentEntityId copiedA = copy->EndpointA.Target;
    const LinkId copiedId = copy->Id;

    Stack.Undo();
    EXPECT_EQ(Links().size(), 1u);
    EXPECT_EQ(AperturesIn(Room), 1u);
    EXPECT_EQ(AperturesIn(Hall), 1u);
    Stack.Redo();
    ASSERT_EQ(Links().size(), 2u);
    EXPECT_NE(ApertureIn(Room, copiedA), nullptr) << "a redo restores the same copies";
    EXPECT_TRUE(std::ranges::any_of(Links(), [&](const WorldLink* link) { return link->Id == copiedId; }));
    Stack.Undo();
    Stack.Undo();
    EXPECT_FALSE(Stack.CanUndo());
}

TEST_F(LinkEditorCommandTest, DuplicatingAnApertureCopiesItAndMakesNoLink)
{
    const PlacedLink placed = PlacePair();
    ASSERT_TRUE(World.SetFocusZone(Room));
    const EntityId source = EntityIn(Room, placed.ApertureA);
    const Transform3f at = FrameIn(Room, placed.ApertureA);
    Stack.Execute(std::make_unique<DuplicateEntitiesCommand>(std::span(&source, 1), std::span(&at, 1),
                                                             Zone(Room).GetScene(), Zone(Room), Selection,
                                                             DuplicateBranchPolicy::Subtree));
    EXPECT_EQ(AperturesIn(Room), 2u);
    EXPECT_EQ(Links().size(), 1u);
    const EntityId copy = Selection.GetPrimarySelection().Entity;
    EXPECT_TRUE(World.ApertureClaims(Zone(Room).GetScene().PersistentIdOf(copy)).empty());
    EXPECT_EQ(StateOfAperture(World.ApertureClaims(Zone(Room).GetScene().PersistentIdOf(copy)), World.ValidationRecords()),
              ApertureState::Unlinked);
}

TEST_F(LinkEditorCommandTest, DuplicatingALinkAloneIsRefused)
{
    const PlacedLink placed = PlacePair();
    const EntityId link = WorldScene().GetScene().EntityWithPersistentId(placed.Link);
    EXPECT_TRUE(WorldConnectionCopyRefusal(WorldScene().GetScene(), std::span(&link, 1)).has_value());

    WorldLink demand;
    demand.Id = World.MintLinkId();
    demand.ZoneA = Room;
    demand.ZoneB = Cellar;
    const EntityId edge = WorldScene().GetScene().CreateEntity(Vec3d::Zero());
    WorldScene().GetScene().GetRegistry().Components.AddComponent(edge, demand);
    EXPECT_FALSE(WorldConnectionCopyRefusal(WorldScene().GetScene(), std::span(&edge, 1)).has_value())
        << "a demand-only link names no aperture";

    LevelTarget level{ World, Stack };
    EditorOperations operations;
    std::vector<std::string> errors;
    ASSERT_TRUE(operations.Register("level", LevelOperations(level, operations), errors));
    const JsonValue answer = operations.Invoke(
        "entity.duplicate",
        *JsonParse(R"({"subjects": [")" + PersistentEntityIdToString(placed.Link) + R"("]})"));
    EXPECT_EQ(answer.Find("code")->AsString(), "link.copied_alone") << JsonStringify(answer);
    EXPECT_EQ(Links().size(), 2u);
}

TEST_F(LinkEditorCommandTest, DeletingAPairRemovesAllThreeAsOneStep)
{
    const PlacedLink placed = PlacePair();
    Stack.Execute(MakeDeleteLinkPairCommand(World, placed.Link, Selection));
    EXPECT_TRUE(Links().empty());
    EXPECT_EQ(AperturesIn(Room), 0u);
    EXPECT_EQ(AperturesIn(Hall), 0u);
    EXPECT_TRUE(Selection.GetSelection().empty());

    Stack.Undo();
    const WorldLink* link = LinkKnownBy(placed.Link);
    ASSERT_NE(link, nullptr);
    EXPECT_NE(ApertureIn(Room, placed.ApertureA), nullptr);
    EXPECT_NE(ApertureIn(Hall, placed.ApertureB), nullptr);
    EXPECT_TRUE(LinkRules(link->Id).empty()) << "the restored ends are the ones the link names";
    Stack.Redo();
    EXPECT_TRUE(Links().empty());
    Stack.Undo();
    Stack.Undo();
    EXPECT_FALSE(Stack.CanUndo());
}

TEST_F(LinkEditorCommandTest, UndoingAPairAfterUndoingItsDeleteRemovesItAgain)
{
    const PlacedLink placed = PlacePair();
    Stack.Execute(MakeDeleteLinkPairCommand(World, placed.Link, Selection));
    Stack.Undo();
    Stack.Undo();
    EXPECT_TRUE(Links().empty()) << "the pair's undo finds the entities the delete's undo restored";
    EXPECT_EQ(AperturesIn(Room), 0u);
    EXPECT_EQ(AperturesIn(Hall), 0u);

    Stack.Redo();
    Stack.Redo();
    EXPECT_TRUE(Links().empty()) << "the delete's redo finds the entities the pair's redo restored";
    Stack.Undo();
    ASSERT_EQ(Links().size(), 1u);
    EXPECT_EQ(AperturesIn(Room), 1u);
    EXPECT_TRUE(LinkRules(LinkKnownBy(placed.Link)->Id).empty());
}

TEST_F(LinkEditorCommandTest, UndoingADuplicatePairAfterUndoingTheCopysDeleteRemovesTheCopy)
{
    const PlacedLink placed = PlacePair();
    Stack.Execute(MakeDuplicateLinkPairCommand(World, placed.Link, Selection));
    const EntityId copied = Selection.GetPrimarySelection().Entity;
    const PersistentEntityId copy = WorldScene().GetScene().PersistentIdOf(copied);
    ASSERT_NE(copy, placed.Link);
    Stack.Execute(MakeDeleteLinkPairCommand(World, copy, Selection));
    Stack.Undo();
    Stack.Undo();
    EXPECT_EQ(Links().size(), 1u);
    EXPECT_EQ(AperturesIn(Room), 1u);
    EXPECT_EQ(AperturesIn(Hall), 1u);
}

TEST_F(LinkEditorCommandTest, DeletingAnApertureLeavesTheLinkInvalidAndRepairable)
{
    const PlacedLink placed = PlacePair();
    const EntityId doomed = EntityIn(Room, placed.ApertureA);
    Stack.Execute(MakeDeleteEntitiesCommand(std::span(&doomed, 1), Zone(Room).GetScene(), Zone(Room), Selection));
    const LinkId id = LinkKnownBy(placed.Link)->Id;
    EXPECT_TRUE(Has(LinkRules(id), "partition.link.endpoint_not_aperture"));
    EXPECT_EQ(StateOfLink(*LinkKnownBy(placed.Link), World.ValidationRecords()), AuthoredLinkState::Invalid);

    const PersistentEntityId spare = Zone(Room).GetScene().PersistentIdOf(AddLooseAperture(Room, { -12, 2, 0 }));
    const std::unique_ptr<IEditorComponentAdapter> adapter = MakeWorldLinkEditorAdapter();
    EditorComponentInspectorContext context = InspectLink(placed.Link);
    ASSERT_EQ(adapter->SetInspectorValue(context, "endpoint_a", PersistentEntityIdToString(spare)),
              PropertyEditResult::Applied);
    EXPECT_EQ(LinkKnownBy(placed.Link)->EndpointA.Target, spare);
    EXPECT_EQ(LinkKnownBy(placed.Link)->ZoneA, Room);
    EXPECT_TRUE(LinkRules(id).empty());
}

TEST_F(LinkEditorCommandTest, MovingAnApertureToAnotherZoneRewritesTheLinksZone)
{
    const PlacedLink placed = PlacePair();
    // A cross-zone move leaves the focused zone, so that zone is focused.
    Focus(Hall);
    const EntityId moving = EntityIn(Hall, placed.ApertureB);
    Stack.Execute(MakeMoveEntitiesToZoneCommand(std::span(&moving, 1), World, Cellar, Selection));

    EXPECT_EQ(LinkKnownBy(placed.Link)->ZoneB, Cellar);
    EXPECT_NE(ApertureIn(Cellar, placed.ApertureB), nullptr) << "the reference holds, ids being world-unique";
    EXPECT_EQ(AperturesIn(Hall), 0u);
    const std::vector<std::string> rules = LinkRules(LinkKnownBy(placed.Link)->Id);
    EXPECT_FALSE(Has(rules, "partition.link.zone_mismatch"));

    Stack.Undo();
    EXPECT_EQ(LinkKnownBy(placed.Link)->ZoneB, Hall);
    EXPECT_NE(ApertureIn(Hall, placed.ApertureB), nullptr);
    EXPECT_EQ(AperturesIn(Cellar), 0u);
    Stack.Redo();
    EXPECT_EQ(LinkKnownBy(placed.Link)->ZoneB, Cellar);
    Stack.Undo();
    EXPECT_FALSE(Stack.CanUndo());
}

TEST_F(LinkEditorCommandTest, AnEndOffersApertureNoOtherLinkNamesAndItsOwn)
{
    const PlacedLink placed = PlacePair();
    const PersistentEntityId spare = Zone(Cellar).GetScene().PersistentIdOf(AddLooseAperture(Cellar, { 0, -20, 0 }));
    const std::unique_ptr<IEditorComponentAdapter> adapter = MakeWorldLinkEditorAdapter();
    const EditorComponentInspectorContext context = InspectLink(placed.Link);
    const std::optional<EntityReferenceFilter> filter = adapter->ReferenceFilter(context, "endpoint_a");
    ASSERT_TRUE(filter.has_value());
    std::vector<std::string> offered;
    for (const EntityReferenceChoice& choice : EntityReferenceCandidates(World, *filter))
        offered.push_back(choice.Value);
    EXPECT_TRUE(Has(offered, PersistentEntityIdToString(placed.ApertureA))) << "its own";
    EXPECT_TRUE(Has(offered, PersistentEntityIdToString(spare))) << "one nothing names";
    EXPECT_FALSE(Has(offered, PersistentEntityIdToString(placed.ApertureB)))
        << "the other end is claimed";
}

TEST_F(LinkEditorCommandTest, TheSheetsShowBothEndsAndLeadFromApertureToLink)
{
    const PlacedLink placed = PlacePair();
    const std::vector<PropertyNode> linkRows = MakeWorldLinkEditorAdapter()->InspectorNodes(InspectLink(placed.Link));
    ASSERT_EQ(linkRows.size(), 1u);
    const PropertyNode* endA = FindProperty(linkRows, "endpoint_a");
    ASSERT_NE(endA, nullptr);
    EXPECT_EQ(endA->Descriptor.Kind, PropertyKind::EntityReference);
    EXPECT_EQ(endA->Value, PersistentEntityIdToString(placed.ApertureA));
    EXPECT_NE(FindProperty(linkRows, "endpoint_b"), nullptr);
    EXPECT_TRUE(FindProperty(linkRows, "zone_a")->Descriptor.Kind != PropertyKind::Choice)
        << "a spatial link's zones follow its ends";

    const std::vector<PropertyNode> apertureRows = MakeLinkApertureEditorAdapter()->InspectorNodes(
        Inspect(Zone(Room), EntityIn(Room, placed.ApertureA)));
    const PropertyNode* linkedTo = FindProperty(apertureRows, "linked_to");
    ASSERT_NE(linkedTo, nullptr);
    EXPECT_TRUE(linkedTo->Descriptor.ReadOnly);
    EXPECT_EQ(linkedTo->Value, PersistentEntityIdToString(placed.Link));
    EXPECT_NE(FindProperty(apertureRows, "half_extents"), nullptr);
}

TEST_F(LinkEditorCommandTest, CarryingLiveLightIsOneUndoableStepFromTheLinksSheet)
{
    const PlacedLink placed = PlacePair();
    EXPECT_FALSE(LinkKnownBy(placed.Link)->CarriesLiveLight) << "a new pair carries none";
    const std::unique_ptr<IEditorComponentAdapter> adapter = MakeWorldLinkEditorAdapter();
    EditorComponentInspectorContext context = InspectLink(placed.Link);
    const std::vector<PropertyNode> rows = adapter->InspectorNodes(context);
    const PropertyNode* row = FindProperty(rows, "carries_live_light");
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(row->Descriptor.Kind, PropertyKind::Toggle);
    EXPECT_EQ(row->Descriptor.Label, "Carries Live Light");
    EXPECT_NE(row->Descriptor.Tooltip.find("frame time"), std::string::npos);
    EXPECT_EQ(row->Value, "false");

    ASSERT_EQ(adapter->SetInspectorValue(context, "carries_live_light", "true"), PropertyEditResult::Applied);
    EXPECT_TRUE(LinkKnownBy(placed.Link)->CarriesLiveLight);
    EXPECT_EQ(FindProperty(adapter->InspectorNodes(context), "carries_live_light")->Value, "true");
    EXPECT_EQ(adapter->SetInspectorValue(context, "carries_live_light", "maybe"), PropertyEditResult::Refused);
    Stack.Undo();
    EXPECT_FALSE(LinkKnownBy(placed.Link)->CarriesLiveLight);
    Stack.Redo();
    EXPECT_TRUE(LinkKnownBy(placed.Link)->CarriesLiveLight);
}

TEST_F(LinkEditorCommandTest, TheMinimumRiseIsOneUndoableStepWhereAnEndLiesInAFloor)
{
    LinkApertureSite inTheFloor = Site(Hall, { 10, 0, 0 });
    inTheFloor.Frame.Rotation = Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(90.0f));
    PlacedLink placed = MakePlaceLinkCommand(World, Site(Room, { -10, 2, 0 }), inTheFloor, WorldLink{}, &Selection);
    Stack.Execute(std::move(placed.Command));
    const std::unique_ptr<IEditorComponentAdapter> adapter = MakeWorldLinkEditorAdapter();
    EditorComponentInspectorContext context = InspectLink(placed.Link);
    const std::vector<PropertyNode> rows = adapter->InspectorNodes(context);
    const PropertyNode* row = FindProperty(rows, "minimum_exit_rise");
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(row->Descriptor.Kind, PropertyKind::Number);
    EXPECT_EQ(row->Descriptor.Label, "Minimum Rise");
    EXPECT_NE(row->Descriptor.Tooltip.find("step off onto the edge"), std::string::npos);
    EXPECT_FALSE(row->Descriptor.ReadOnly);
    EXPECT_EQ(row->Value, "1");

    ASSERT_EQ(adapter->SetInspectorValue(context, "minimum_exit_rise", "1.5"), PropertyEditResult::Applied);
    EXPECT_EQ(LinkKnownBy(placed.Link)->MinimumExitRise, 1.5f);
    for (const char* refused : { "-1", "nan", "inf", "high" })
        EXPECT_EQ(adapter->SetInspectorValue(context, "minimum_exit_rise", refused), PropertyEditResult::Refused)
            << refused;
    Stack.Undo();
    EXPECT_EQ(LinkKnownBy(placed.Link)->MinimumExitRise, 1.0f);
    Stack.Redo();
    EXPECT_EQ(LinkKnownBy(placed.Link)->MinimumExitRise, 1.5f);

    ASSERT_EQ(adapter->SetInspectorValue(context, "directions", "B to A"), PropertyEditResult::Applied);
    const std::vector<PropertyNode> oneWay = adapter->InspectorNodes(context);
    EXPECT_TRUE(FindProperty(oneWay, "minimum_exit_rise")->Descriptor.ReadOnly) << "nobody comes out of the floor";
}

TEST_F(LinkEditorCommandTest, GravityOnArrivalIsAChoiceAndOneUndoableStep)
{
    const PlacedLink placed = PlacePair();
    const std::unique_ptr<IEditorComponentAdapter> adapter = MakeWorldLinkEditorAdapter();
    EditorComponentInspectorContext context = InspectLink(placed.Link);
    const std::vector<PropertyNode> rows = adapter->InspectorNodes(context);
    const PropertyNode* row = FindProperty(rows, "gravity");
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(row->Descriptor.Kind, PropertyKind::Choice);
    EXPECT_EQ(row->Descriptor.Label, "Gravity on Arrival");
    EXPECT_EQ(row->Descriptor.Choices, (std::vector<std::string>{ "World stays down", "Turns with the doorway" }));
    EXPECT_NE(row->Descriptor.Tooltip.find("walk out onto a wall"), std::string::npos);
    EXPECT_EQ(row->Value, "World stays down") << "what a new link does";

    ASSERT_EQ(adapter->SetInspectorValue(context, "gravity", "Turns with the doorway"), PropertyEditResult::Applied);
    EXPECT_EQ(LinkKnownBy(placed.Link)->Gravity, LinkGravity::Carried);
    EXPECT_EQ(FindProperty(adapter->InspectorNodes(context), "gravity")->Value, "Turns with the doorway");
    EXPECT_EQ(adapter->SetInspectorValue(context, "gravity", "sideways"), PropertyEditResult::Refused);
    Stack.Undo();
    EXPECT_EQ(LinkKnownBy(placed.Link)->Gravity, LinkGravity::Preserved);
    Stack.Redo();
    EXPECT_EQ(LinkKnownBy(placed.Link)->Gravity, LinkGravity::Carried);
}

TEST_F(LinkEditorCommandTest, AGravityNoOptionHasIsShownAsNoChoiceMade)
{
    const PlacedLink placed = PlacePair();
    EditorScene& scene = WorldScene().GetScene();
    scene.GetRegistry().Components.TryGet<WorldLink>(scene.EntityWithPersistentId(placed.Link))->Gravity =
        static_cast<LinkGravity>(7);
    const EditorComponentInspectorContext context = InspectLink(placed.Link);
    const std::vector<PropertyNode> rows = MakeWorldLinkEditorAdapter()->InspectorNodes(context);
    const PropertyNode* row = FindProperty(rows, "gravity");
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(row->Descriptor.Choices.size(), 2u);
    EXPECT_EQ(row->Value, "");
}

TEST_F(LinkEditorCommandTest, TheMinimumRiseIsShutWithAReasonWhereGravityTurnsWithTheDoorway)
{
    LinkApertureSite inTheFloor = Site(Hall, { 10, 0, 0 });
    inTheFloor.Frame.Rotation = Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(90.0f));
    WorldLink carrying;
    carrying.Gravity = LinkGravity::Carried;
    PlacedLink placed = MakePlaceLinkCommand(World, Site(Room, { -10, 2, 0 }), inTheFloor, carrying, &Selection);
    Stack.Execute(std::move(placed.Command));
    EditorComponentInspectorContext context = InspectLink(placed.Link);
    const std::vector<PropertyNode> rows = MakeWorldLinkEditorAdapter()->InspectorNodes(context);
    const PropertyNode* row = FindProperty(rows, "minimum_exit_rise");
    ASSERT_NE(row, nullptr);
    EXPECT_TRUE(row->Descriptor.ReadOnly);
    EXPECT_TRUE(row->Descriptor.Tooltip.starts_with("Gravity turns with the doorway"));
}

TEST_F(LinkEditorCommandTest, TheMinimumRiseIsShutWithAReasonWhereNoEndLiesInAFloor)
{
    const PlacedLink placed = PlacePair();
    EditorComponentInspectorContext context = InspectLink(placed.Link);
    const std::vector<PropertyNode> rows = MakeWorldLinkEditorAdapter()->InspectorNodes(context);
    const PropertyNode* row = FindProperty(rows, "minimum_exit_rise");
    ASSERT_NE(row, nullptr);
    EXPECT_TRUE(row->Descriptor.ReadOnly);
    EXPECT_TRUE(row->Descriptor.Tooltip.starts_with("Nothing comes up out of a floor through this link"));
}

TEST_F(LinkEditorCommandTest, TheLinkDrawsBothEndsAndEitherPicksIt)
{
    const PlacedLink placed = PlacePair();
    const EntityId link = WorldScene().GetScene().EntityWithPersistentId(placed.Link);
    ViewportAffordanceOutput output;
    MakeWorldLinkEditorAdapter()->BuildViewport({ .World = World,
                                                  .Document = WorldScene(),
                                                  .Scene = WorldScene().GetScene(),
                                                  .Commands = Stack,
                                                  .Entity = link,
                                                  .Transform = Transform3f::Identity(),
                                                  .Selected = false },
                                                output);
    ASSERT_EQ(output.PickProxies.size(), 2u);
    for (const EditorPickProxy& proxy : output.PickProxies)
        EXPECT_EQ(proxy.Entity, link);
    EXPECT_NEAR(output.PickProxies[0].LocalToWorld.Position.X, -10.0f, kNear);
    EXPECT_NEAR(output.PickProxies[1].LocalToWorld.Position.X, 10.0f, kNear);
}

TEST_F(LinkEditorCommandTest, ALinkBetweenFacesMakesThePairWithTheZoneFocused)
{
    Focus(Room);
    const EntityId door = AddWall(Room, -10, 1.0f, 2.2f);
    const EntityId arch = AddWall(Hall, 10, 1.6f, 2.0f);
    PlacedLink placed = MakeLinkBetweenFaces(World, { Room, FaceLooking(Room, door, { 1, 0, 0 }) },
                                             { Hall, FaceLooking(Hall, arch, { -1, 0, 0 }) }, WorldLink{}, &Selection);
    ASSERT_NE(placed.Command, nullptr);
    Stack.Execute(std::move(placed.Command));
    EXPECT_EQ(World.FocusZone(), Room) << "the focus does not move";
    ASSERT_EQ(Links().size(), 1u);
    const WorldLink link = *Links().front();
    EXPECT_EQ(link.ZoneA, Room);
    EXPECT_EQ(link.ZoneB, Hall);
    EXPECT_EQ(ApertureIn(Room, link.EndpointA.Target)->HalfExtents, (Vec2d{ 0.5f, 1.0f }))
        << "as wide and tall as the smaller face";
    const Transform3f standing = FrameIn(Room, link.EndpointA.Target);
    EXPECT_NEAR(standing.Position.Y, 1.0f, kNear) << "standing on the face's bottom edge";
    EXPECT_NEAR(standing.Position.X, -9.75f, kNear) << "on the face";
    EXPECT_NEAR(standing.Forward().X, 1.0f, kNear) << "its front looks out of the wall, where a traveller comes from";
    const SelectableRef selected = Selection.GetPrimarySelection();
    EXPECT_EQ(selected.Registry, Zone(Room).GetRegistry().Id);
    EXPECT_EQ(selected.Entity, EntityIn(Room, link.EndpointA.Target)) << "the focused zone's aperture is selected";

    Stack.Undo();
    EXPECT_TRUE(Links().empty());
    EXPECT_EQ(AperturesIn(Room), 0u);
    EXPECT_EQ(AperturesIn(Hall), 0u);
    EXPECT_FALSE(Stack.CanUndo());
}

TEST_F(LinkEditorCommandTest, PlaceAtFitsAnApertureToEachFace)
{
    const EntityId close = AddWall(Room, -10, 1.2f, 2.4f);
    const EntityId far = AddWall(Hall, 10, 1.2f, 2.4f);
    LevelTarget level{ World, Stack };
    EditorOperations operations;
    std::vector<std::string> errors;
    ASSERT_TRUE(operations.Register("level", LevelOperations(level, operations), errors));
    const std::string farId = PersistentEntityIdToString(Zone(Hall).GetScene().PersistentIdOf(far));
    const std::string near = PersistentEntityIdToString(Zone(Room).GetScene().PersistentIdOf(close));
    const std::string faces = R"({"brush_a": ")" + near + R"(", "face_a": "east", "brush_b": ")" + farId
        + R"(", "face_b": "west")";
    const std::string arguments = faces + R"(, "directions": "a_to_b"})";
    ASSERT_EQ(operations.Invoke("draft.begin", *JsonParse(R"({"label": "A portal"})")).Find("status")->AsString(), "ok");
    const JsonValue drafted = operations.Invoke("link.place_at", *JsonParse(arguments));
    EXPECT_EQ(drafted.Find("code")->AsString(), "draft.single_document") << JsonStringify(drafted);
    EXPECT_TRUE(Links().empty()) << "refused before anything was made";
    ASSERT_EQ(operations.Invoke("draft.write", *JsonParse("{}")).Find("status")->AsString(), "ok");

    // History made before the link survives it.
    Stack.Execute(std::make_unique<PlaceEntityCommand>("", Transform3f::Identity(), WorldScene(), Selection));
    const JsonValue answer = operations.Invoke("link.place_at", *JsonParse(arguments));
    ASSERT_EQ(answer.Find("status")->AsString(), "ok") << JsonStringify(answer);
    const JsonValue& data = *answer.Find("data");
    EXPECT_TRUE(data.Find("problems")->AsArray().empty()) << JsonStringify(answer);
    EXPECT_EQ(data.Find("created")->AsArray().size(), 3u) << "answered as every mutation is";
    EXPECT_NE(data.Find("revision"), nullptr);
    EXPECT_TRUE(World.IsWorldSceneFocused());
    ASSERT_EQ(Links().size(), 1u);
    const WorldLink link = *Links().front();
    EXPECT_EQ(link.Directions, DockDirectionAToB);
    EXPECT_EQ(ApertureIn(Hall, link.EndpointB.Target)->HalfExtents, (Vec2d{ 0.6f, 1.2f }));
    EXPECT_EQ(data.Find("aperture_b")->Find("id")->AsString(), PersistentEntityIdToString(link.EndpointB.Target));

    Stack.Undo();
    EXPECT_TRUE(Links().empty());
    ASSERT_TRUE(Stack.CanUndo());
    Stack.Undo();
    EXPECT_FALSE(Stack.CanUndo());

    const std::string twice = R"({"brush_a": ")" + near + R"(", "face_a": "east", "brush_b": ")" + near
        + R"(", "face_b": "east"})";
    EXPECT_EQ(operations.Invoke("link.place_at", *JsonParse(twice)).Find("code")->AsString(), "link.same_face");
    EXPECT_TRUE(Links().empty());

    ASSERT_TRUE(World.SetFocusZone(Room));
    const JsonValue refused = operations.Invoke("link.place_at", *JsonParse(faces + "}"));
    EXPECT_EQ(refused.Find("code")->AsString(), "link.needs_world_scene");
}

TEST_F(LinkEditorCommandTest, AClickOnAReadOnlyReferenceSelectsItsTarget)
{
    const PlacedLink placed = PlacePair();
    EditorComponentAdapterRegistry adapters;
    ASSERT_TRUE(adapters.Register(MakeLinkApertureEditorAdapter()));
    ASSERT_TRUE(adapters.Register(MakeWorldLinkEditorAdapter()));
    ComponentPropertySource source(World, Selection, Stack, adapters);
    const std::vector<PropertySection> sections{ { .Source = &source } };
    PropertySheet sheet;

    Focus(Room);
    Select(Zone(Room), EntityIn(Room, placed.ApertureA));
    std::vector<UiRow> rows = PresentOpen(sheet, sections);
    const std::optional<std::size_t> linkedTo = RowOf(rows, ":linked_to");
    ASSERT_TRUE(linkedTo.has_value());
    EXPECT_FALSE(rows[*linkedTo].Editable);
    ASSERT_TRUE(sheet.ClickFollows(*linkedTo, /*ctrl*/ false));
    ASSERT_EQ(sheet.Act(sections, *linkedTo, EntityReferenceVerbs::Select), PropertyEditResult::Applied);
    EXPECT_TRUE(World.IsWorldSceneFocused());
    EXPECT_EQ(Selection.GetPrimarySelection().Entity, WorldScene().GetScene().EntityWithPersistentId(placed.Link));

    // A reference that can be set opens its choices unless Ctrl follows it.
    rows = PresentOpen(sheet, sections);
    const std::optional<std::size_t> endA = RowOf(rows, ":endpoint_a");
    ASSERT_TRUE(endA.has_value());
    EXPECT_TRUE(rows[*endA].Editable);
    EXPECT_FALSE(sheet.ClickFollows(*endA, /*ctrl*/ false));
    EXPECT_TRUE(sheet.ClickFollows(*endA, /*ctrl*/ true));

    // One that names nothing has nowhere to go.
    Focus(Cellar);
    Select(Zone(Cellar), AddLooseAperture(Cellar, { 0, -20, 0 }));
    rows = PresentOpen(sheet, sections);
    const std::optional<std::size_t> unlinked = RowOf(rows, ":linked_to");
    ASSERT_TRUE(unlinked.has_value());
    EXPECT_TRUE(sheet.ClickFollows(*unlinked, /*ctrl*/ false));
    EXPECT_NE(sheet.Act(sections, *unlinked, EntityReferenceVerbs::Select), PropertyEditResult::Applied);
    EXPECT_EQ(World.FocusZone(), Cellar);
}

TEST_F(LinkEditorCommandTest, ALinkOrDockAddedFromTheSheetHasAnIdOfItsOwn)
{
    const PlacedLink placed = PlacePair();
    const LinkId placedId = LinkKnownBy(placed.Link)->Id;
    EditorComponentAdapterRegistry adapters;
    ASSERT_TRUE(adapters.Register(MakeWorldLinkEditorAdapter()));
    ASSERT_TRUE(adapters.Register(MakeWorldDockEditorAdapter()));
    ComponentPropertySource source(World, Selection, Stack, adapters);
    EditorScene& scene = WorldScene().GetScene();
    const ::World& components = scene.GetRegistry().Components;

    const EntityId linkEntity = scene.CreateEntity(Vec3d::Zero());
    Select(WorldScene(), linkEntity);
    ASSERT_EQ(source.Act("components", "add", "World Link"), PropertyEditResult::Applied);
    const WorldLink* added = components.TryGet<WorldLink>(linkEntity);
    ASSERT_NE(added, nullptr);
    EXPECT_NE(added->Id.Value, 0u);
    EXPECT_NE(added->Id, placedId);

    const EntityId dockEntity = scene.CreateEntity(Vec3d::Zero());
    const EntityId secondDockEntity = scene.CreateEntity(Vec3d(0.0f, 0.0f, 4.0f));
    Selection.SetSelection({ SelectableRef::EntitySelection(scene.GetRegistry().Id, dockEntity),
                             SelectableRef::EntitySelection(scene.GetRegistry().Id, secondDockEntity) });
    ASSERT_EQ(source.Act("components", "add", "World Dock"), PropertyEditResult::Applied);
    const WorldDock* dock = components.TryGet<WorldDock>(dockEntity);
    const WorldDock* secondDock = components.TryGet<WorldDock>(secondDockEntity);
    ASSERT_NE(dock, nullptr);
    ASSERT_NE(secondDock, nullptr);
    EXPECT_NE(dock->Id.Value, 0u);
    EXPECT_NE(secondDock->Id.Value, 0u);
    EXPECT_NE(dock->Id, secondDock->Id) << "docks added together share an id";
}
TEST_F(LinkEditorCommandTest, AFloorLinkedToAWallIsOneStepThatDirtiesBothZonesAndRestoresThem)
{
    const EntityId floor = AddFloor(Room, { -10, 0, 0 }, 3.0f, 4.0f);
    const EntityId wall = AddWall(Hall, 10, 2.0f, 2.4f);
    for (const ZoneId zone : { Room, Hall })
        Zone(zone).MarkDirty(false);
    const std::size_t inRoom = Zone(Room).GetScene().GetEntityCount();
    const std::size_t inHall = Zone(Hall).GetScene().GetEntityCount();

    PlacedLink placed = MakeLinkBetweenFaces(World, { Room, FaceLooking(Room, floor, { 0, 1, 0 }) },
                                             { Hall, FaceLooking(Hall, wall, { -1, 0, 0 }) }, WorldLink{}, nullptr);
    Stack.Execute(std::move(placed.Command));
    EXPECT_TRUE(Zone(Room).IsDirty());
    EXPECT_TRUE(Zone(Hall).IsDirty());
    EXPECT_TRUE(LinkRules(LinkKnownBy(placed.Link)->Id).empty()) << "a link at a tilt is a valid one";
    EXPECT_EQ(ApertureIn(Room, placed.ApertureA)->HalfExtents, (Vec2d{ 1.0f, 1.2f }));
    const Transform3f opening = FrameIn(Room, placed.ApertureA);
    EXPECT_NEAR((opening.Position - Vec3d{ -10, 0, 0 }).Magnitude(), 0.0f, kNear) << "in the middle of the floor";
    EXPECT_NEAR(opening.Forward().Y, 1.0f, kNear) << "fallen into from above";
    EXPECT_NEAR(FrameIn(Hall, placed.ApertureB).Position.Y, 1.2f, kNear) << "standing on the wall's bottom edge";

    Stack.Undo();
    EXPECT_FALSE(Stack.CanUndo());
    EXPECT_TRUE(Links().empty());
    EXPECT_EQ(Zone(Room).GetScene().GetEntityCount(), inRoom);
    EXPECT_EQ(Zone(Hall).GetScene().GetEntityCount(), inHall);
}

TEST_F(LinkEditorCommandTest, EndsThatDoNotMatchOrHaveNoSizeAreRefusedAtATilt)
{
    const EntityId floor = AddFloor(Room, { -10, 0, 0 }, 3.0f, 4.0f);
    const EntityId wall = AddWall(Hall, 10, 2.0f, 2.4f);
    PlacedLink placed = MakeLinkBetweenFaces(World, { Room, FaceLooking(Room, floor, { 0, 1, 0 }) },
                                             { Hall, FaceLooking(Hall, wall, { -1, 0, 0 }) }, WorldLink{}, nullptr);
    Stack.Execute(std::move(placed.Command));
    const LinkId link = LinkKnownBy(placed.Link)->Id;
    const auto rulesWithFloorOpening = [&](Vec2d halfExtents) {
        Zone(Room).GetScene().SetComponent(EntityIn(Room, placed.ApertureA), LinkAperture{ halfExtents });
        World.Revalidate();
        return LinkRules(link);
    };
    EXPECT_TRUE(Has(rulesWithFloorOpening({ 1.0f, 1.0f }), "partition.link.extents_differ"));
    EXPECT_TRUE(Has(rulesWithFloorOpening({ 1.0f, 0.0f }), "partition.link.aperture_invalid"));
    EXPECT_TRUE(rulesWithFloorOpening({ 1.0f, 1.2f }).empty());
}

TEST_F(LinkEditorCommandTest, PlaceAtTakesTheWayTheTopOfAFloorOpeningPoints)
{
    const std::string floor = PersistentEntityIdToString(
        Zone(Room).GetScene().PersistentIdOf(AddFloor(Room, { -10, 0, 0 }, 3.0f, 4.0f)));
    const std::string wall =
        PersistentEntityIdToString(Zone(Hall).GetScene().PersistentIdOf(AddWall(Hall, 10, 2.0f, 2.4f)));
    LevelTarget level{ World, Stack };
    EditorOperations operations;
    std::vector<std::string> errors;
    ASSERT_TRUE(operations.Register("level", LevelOperations(level, operations), errors));
    const auto topOfFloorOpening = [&](const std::string& tops) {
        const JsonValue answer = operations.Invoke(
            "link.place_at", *JsonParse(R"({"brush_a": ")" + floor + R"(", "face_a": "up", "brush_b": ")" + wall
                                        + R"(", "face_b": "west")" + tops + "}"));
        EXPECT_EQ(answer.Find("status")->AsString(), "ok") << JsonStringify(answer);
        const Vec3d top = FrameIn(Room, Links().front()->EndpointA.Target).Up();
        EXPECT_NEAR(FrameIn(Hall, Links().front()->EndpointB.Target).Up().Y, 1.0f, kNear) << "a wall has its own up";
        Stack.Undo();
        return top;
    };
    EXPECT_NEAR(topOfFloorOpening(R"(, "up_a": "east", "up_b": "south")").X, 1.0f, kNear);
    EXPECT_NEAR(topOfFloorOpening(R"(, "up_a": "north")").Z, -1.0f, kNear);
    EXPECT_NEAR(std::abs(topOfFloorOpening("").Z), 1.0f, kNear) << "along the floor's longest edge";
}

TEST_F(LinkEditorCommandTest, AQuarterTurnTurnsOneApertureClockwiseAndLeavesItsPartner)
{
    const PlacedLink placed = PlacePair();
    const Transform3f before = FrameIn(Room, placed.ApertureA);
    const Transform3f partner = FrameIn(Hall, placed.ApertureB);
    const std::unique_ptr<IEditorComponentAdapter> adapter = MakeLinkApertureEditorAdapter();
    EditorComponentInspectorContext context = Inspect(Zone(Room), EntityIn(Room, placed.ApertureA));
    const auto turn = [&] { return adapter->ActInspector(context, "aperture", "quarter_turn", {}); };
    ASSERT_EQ(turn(), PropertyEditResult::Applied);

    const Transform3f after = FrameIn(Room, placed.ApertureA);
    EXPECT_EQ(after.Position, before.Position);
    EXPECT_NEAR(after.Forward().Dot(before.Forward()), 1.0f, kNear) << "about the normal";
    const Vec3d rightOfAViewerInFront = (-before.Forward()).Cross(before.Up());
    EXPECT_NEAR(after.Up().Dot(rightOfAViewerInFront), 1.0f, kNear);
    EXPECT_EQ(FrameIn(Hall, placed.ApertureB), partner);
    EXPECT_TRUE(LinkRules(LinkKnownBy(placed.Link)->Id).empty());

    Stack.Undo();
    EXPECT_EQ(FrameIn(Room, placed.ApertureA), before);
    for (int quarter = 0; quarter < 4; ++quarter)
        ASSERT_EQ(turn(), PropertyEditResult::Applied);
    EXPECT_NEAR(FrameIn(Room, placed.ApertureA).Up().Dot(before.Up()), 1.0f, kNear) << "four make a whole turn";

    EditorComponentInspectorContext loose = Inspect(Zone(Cellar), AddLooseAperture(Cellar, { 0, -20, 0 }));
    EXPECT_EQ(adapter->ActInspector(loose, "aperture", "quarter_turn", {}), PropertyEditResult::Applied)
        << "an aperture no link names turns too";
}

TEST_F(LinkEditorCommandTest, PlaceAtSaysWhenItIgnoresATopHint)
{
    const std::string floor = PersistentEntityIdToString(
        Zone(Room).GetScene().PersistentIdOf(AddFloor(Room, { -10, 0, 0 }, 3.0f, 4.0f)));
    const std::string wall =
        PersistentEntityIdToString(Zone(Hall).GetScene().PersistentIdOf(AddWall(Hall, 10, 2.0f, 2.4f)));
    LevelTarget level{ World, Stack };
    EditorOperations operations;
    std::vector<std::string> errors;
    ASSERT_TRUE(operations.Register("level", LevelOperations(level, operations), errors));
    const auto ignoredBy = [&](const std::string& faces, const std::string& tops) {
        const JsonValue answer = operations.Invoke(
            "link.place_at", *JsonParse(R"({"brush_a": ")" + floor + R"(", "brush_b": ")" + wall + R"(", )" + faces
                                        + R"(, )" + tops + "}"));
        EXPECT_EQ(answer.Find("status")->AsString(), "ok") << JsonStringify(answer);
        std::vector<std::string> messages;
        for (const JsonValue& problem : answer.Find("data")->Find("problems")->AsArray())
            if (problem.Find("rule")->AsString() == "link.top_hint_ignored")
                messages.push_back(problem.Find("message")->AsString());
        Stack.Undo();
        return messages;
    };
    const std::string floorToWall = R"("face_a": "up", "face_b": "west")";
    EXPECT_TRUE(ignoredBy(floorToWall, R"("up_a": "east")").empty()) << "a floor takes it";
    EXPECT_EQ(ignoredBy(floorToWall, R"("up_a": "east", "up_b": "up")").size(), 1u) << "a wall does not";
    EXPECT_EQ(ignoredBy(floorToWall, R"("up_b": "east")").size(), 1u);
    const std::vector<std::string> alongTheNormal = ignoredBy(floorToWall, R"("up_a": "up")");
    ASSERT_EQ(alongTheNormal.size(), 1u) << "straight through the floor";
    EXPECT_TRUE(alongTheNormal.front().starts_with("up_a")) << alongTheNormal.front();
    EXPECT_TRUE(ignoredBy(floorToWall, "\"directions\": \"both\"").empty()) << "none asked, none ignored";
}
} // namespace
