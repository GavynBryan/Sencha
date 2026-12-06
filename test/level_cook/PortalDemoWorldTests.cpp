// The portal demo world (templates/fps/assets/portal_demo.sworld) as authored:
// its links validate and keep up, every aperture has the room traversal needs,
// both links resolve Active, and the camera poses the demo's stills use
// (docs/renderer/linked-views.md, "Demo") see what the doc says they see.

#include "../runtime/LinkedViewTestScene.h"

#include "document/DocumentSerialization.h"
#include "document/WorldDocument.h"

#include "ArenaComponents.h"

#include <core/json/JsonParser.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/WorldComponentSchema.h>
#include <math/geometry/3d/Aabb3d.h>
#include <ecs/StoragePartitionSet.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>
#include <physics/components/CharacterController.h>
#include <render/ApertureOcclusion.h>
#include <render/RenderQueue.h>
#include <render/LinkedViewSelection.h>
#include <world/ComponentRegistrar.h>
#include <world/RuntimeComponentSchema.h>
#include <world/RuntimeWorld.h>
#include <world/build/EntityBuildPackage.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/serialization/SceneSerializer.h>
#include <world/transform/TransformComponents.h>
#include <zone/ResolvedLinks.h>
#include <zone/WorldConnectionComponents.h>
#include <zone/WorldLinkValidation.h>
#include <zone/WorldTopologyCook.h>
#include <zone/ZonePackageImporter.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace LinkedViewTestScene;

namespace
{
const std::filesystem::path kAssets = std::filesystem::path(SENCHA_REPO_ROOT) / "templates/fps/assets";
constexpr LinkId kRoomLink{ 0x70d7a1e5e0000001 };
constexpr LinkId kTurningLink{ 0x70d7a1e5e0000002 };
// The fps pawn's capsule: its prefab states no dimensions, so it walks with the component's.
const CharacterController kPawn{};

struct DemoWorld
{
    LoggingProvider Logging;
    WorldDocument World{ Logging };
    std::vector<AuthoredDockCookInput> Docks;
    std::vector<AuthoredLinkCookInput> Links;
    std::vector<AuthoredApertureCookInput> Apertures;
    std::vector<ZoneId> Zones;

    DemoWorld()
    {
        RegisterDocumentSerializers();
        ComponentRegistrar registrar(nullptr, &EditorSceneSerializers(), nullptr);
        RegisterArenaComponents(registrar);
        EXPECT_TRUE(World.LoadWorld((kAssets / "portal_demo.sworld").string()));
        EXPECT_TRUE(World.CollectAuthoredTopology(Docks, Links));
        World.VisitOpenZones([&](ZoneId zone, EditorDocument& document, const auto&) {
            Zones.push_back(zone);
            WorldDocument::CollectAuthoredApertures(document, zone, Apertures);
        });
    }
};

// The world as resolution sees it once its one zone is resident.
struct ResolvedDemo
{
    WorldComponentSchema Schema;
    RuntimeWorld Runtime;
    ResolvedLinks Resolved;

    static WorldComponentSchema EngineSchema()
    {
        WorldComponentSchema schema;
        ComponentSerializerRegistry serializers;
        ComponentRegistrar registrar(&schema, &serializers, nullptr);
        RegisterEngineComponents(registrar);
        schema.Seal();
        return schema;
    }

    explicit ResolvedDemo(const DemoWorld& demo)
        : Schema(EngineSchema())
        , Runtime(Schema)
    {
        EntityBuildPackage links;
        for (const AuthoredLinkCookInput& link : demo.Links)
            EXPECT_TRUE(links.AddComponent<WorldLink>(links.CreateEntity(), link.Link));
        ZoneImportError error;
        EXPECT_TRUE(ImportPackageIntoPartition(Runtime.Entities(), Schema, links, PersistentStoragePartition,
                                               ZoneStateScope{}, &error))
            << error.Message;

        EntityBuildPackage zone;
        for (const AuthoredApertureCookInput& aperture : demo.Apertures)
        {
            const PackageEntityId entity = zone.CreateEntity();
            EXPECT_TRUE(zone.AddComponent<PersistentIdComponent>(entity, { aperture.Id }));
            EXPECT_TRUE(zone.SetPersistentId(entity, aperture.Id));
            EXPECT_TRUE(zone.AddComponent<LocalTransform>(entity, LocalTransform{ aperture.Transform }));
            EXPECT_TRUE(zone.AddComponent<LinkAperture>(entity, aperture.Aperture));
        }
        const ZoneParticipation played{ .Visible = true, .Physics = true, .Logic = true, .Audio = true };
        EXPECT_TRUE(ImportZonePackage(Runtime, Schema, demo.Zones.front(), zone, played, &error)) << error.Message;
        Runtime.FlushLifecycleRequests();
        (void)Runtime.BeginResidencyProcessing();
        Runtime.FinalizeResidencyProcessing();
        Resolved.Update(Runtime);
    }
};

// Each authored brush's world box, read from the zone scene; the demo's brushes are unturned.
std::vector<Aabb3d> BrushBoxes()
{
    std::ifstream file(kAssets / "levels/portal_demo.sscene");
    const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    const std::optional<JsonValue> scene = JsonParse(text);
    std::vector<Aabb3d> boxes;
    if (!scene.has_value())
        return boxes;
    const JsonValue& meshes = *scene->Find("brush_meshes");
    for (const JsonValue& entity : scene->Find("entities")->AsArray())
    {
        const JsonValue* brush = entity.Find("components")->Find("brush");
        if (brush == nullptr)
            continue;
        const JsonValue& position = *entity.Find("components")->Find("Transform")->Find("local")->Find("position");
        const Vec3d at(static_cast<float>(position.AsArray()[0].AsNumber()),
                       static_cast<float>(position.AsArray()[1].AsNumber()),
                       static_cast<float>(position.AsArray()[2].AsNumber()));
        const std::string id = std::to_string(static_cast<int>(brush->Find("id")->AsNumber()));
        Aabb3d box = Aabb3d::Empty();
        for (const JsonValue& vertex : meshes.Find(id)->Find("vertices")->AsArray())
            box.ExpandToInclude(at + Vec3d(static_cast<float>(vertex.AsArray()[0].AsNumber()),
                                           static_cast<float>(vertex.AsArray()[1].AsNumber()),
                                           static_cast<float>(vertex.AsArray()[2].AsNumber())));
        boxes.push_back(box);
    }
    return boxes;
}

bool Overlaps(const Aabb3d& a, const Aabb3d& b)
{
    return a.Min.X < b.Max.X && b.Min.X < a.Max.X && a.Min.Y < b.Max.Y && b.Min.Y < a.Max.Y && a.Min.Z < b.Max.Z
        && b.Min.Z < a.Max.Z;
}

std::vector<LinkedViewKey> ViewsFrom(const ResolvedDemo& demo, const CameraRenderData& eye)
{
    LinkedViewSelection selection;
    selection.Select(demo.Resolved.Active(), demo.Resolved.Waiting(), eye, LinkedViewSettings{}, {});
    std::vector<LinkedViewKey> keys;
    for (const LinkedViewRequest& request : selection.Chosen())
        keys.push_back(request.Key);
    return keys;
}
} // namespace

TEST(PortalDemoWorld, ItsLinksValidateAndKeepUp)
{
    DemoWorld demo;
    ASSERT_EQ(demo.Links.size(), 2u);
    ASSERT_EQ(demo.Apertures.size(), 4u);
    const std::vector<ContentRiskRecord> records =
        ValidateAuthoredLinks(demo.World.Manifest(), demo.Docks, demo.Links, demo.Apertures, demo.Zones);
    for (const ContentRiskRecord& record : records)
        ADD_FAILURE() << record.RuleId << ": " << record.Message;
}

// Traversal commits once a capsule's centre passes the plane inside the
// rectangle less its radius (docs/zone/links.md, "Character traversal"). Wherever
// in that rectangle it passes, the whole capsule must be free a radius and the
// margin behind the plane; and the rim must close the rectangle's edges within the
// capsule's skin, or a centre passes behind the plane outside it and never commits.
TEST(PortalDemoWorld, EveryApertureHasTheRoomTraversalNeeds)
{
    DemoWorld demo;
    const std::vector<Aabb3d> brushes = BrushBoxes();
    ASSERT_FALSE(brushes.empty());
    const float depth = kPawn.Radius + ApertureTolerance::RecessMargin;
    const float rim = kPawn.SkinWidth - ApertureTolerance::CapsuleFit;
    const auto solid = [&](const Vec3d& point) {
        return std::ranges::any_of(brushes, [&](const Aabb3d& brush) { return brush.Contains(point); });
    };
    for (const AuthoredApertureCookInput& aperture : demo.Apertures)
    {
        const ApertureFrame frame = MakeApertureFrame(aperture.Transform, aperture.Aperture.HalfExtents);
        const Vec3d right = frame.Right * (frame.HalfExtents.X - ApertureTolerance::CapsuleFit);
        const Vec3d up = frame.Up * (frame.HalfExtents.Y - ApertureTolerance::CapsuleFit);
        Aabb3d swept = Aabb3d::Empty();
        for (const float behind : { ApertureTolerance::CapsuleFit, depth })
            for (const float x : { -1.0f, 1.0f })
                for (const float y : { -1.0f, 1.0f })
                    swept.ExpandToInclude(frame.Origin - frame.Normal * behind + right * x + up * y);
        for (const Aabb3d& brush : brushes)
            EXPECT_FALSE(Overlaps(swept, brush)) << "aperture " << aperture.Id.Value << " meets a brush in its recess";

        const Vec3d inside = frame.Origin - frame.Normal * (kPawn.Radius * 0.5f);
        const Vec3d edges[] = { frame.Right * (frame.HalfExtents.X + rim), frame.Right * -(frame.HalfExtents.X + rim),
                                frame.Up * (frame.HalfExtents.Y + rim), frame.Up * -(frame.HalfExtents.Y + rim) };
        for (const Vec3d& edge : edges)
            EXPECT_TRUE(solid(inside + edge)) << "aperture " << aperture.Id.Value << " is open past its edge at ("
                                              << edge.X << ", " << edge.Y << ", " << edge.Z << ")";
    }
}

TEST(PortalDemoWorld, BothLinksResolveActiveAndUpright)
{
    DemoWorld demo;
    ResolvedDemo resolved(demo);
    ASSERT_EQ(resolved.Resolved.Active().size(), 2u);
    for (const ResolvedLink& link : resolved.Resolved.Active())
        EXPECT_TRUE(link.Upright) << link.Id.Value;
    const ResolvedLink* turning = resolved.Resolved.Find(kTurningLink);
    ASSERT_NE(turning, nullptr);
    // Walking north into the turning arch comes out heading east in the hall.
    const Vec3d heading = turning->AToB.Rotation.RotateVector(Vec3d(0.0f, 0.0f, -1.0f));
    EXPECT_NEAR(heading.X, 1.0f, 1.0e-4f);
    EXPECT_NEAR(heading.Z, 0.0f, 1.0e-4f);
}

// The poses the Demo section captures, x y z yaw pitch as render_host.camera.pose takes them.
TEST(PortalDemoWorld, EachStillsPoseSeesWhatTheDocSays)
{
    DemoWorld demo;
    ResolvedDemo resolved(demo);
    const LinkedViewKey roomFront{ kRoomLink, DockSide::A };
    const LinkedViewKey roomBack{ kRoomLink, DockSide::B };
    const LinkedViewKey turning{ kTurningLink, DockSide::A };

    // (a) Facing the arch: the room through it, and only that view.
    EXPECT_EQ(ViewsFrom(resolved, Eye(Vec3d{ 0.0f, 1.7f, -2.0f }, 0.0f)), std::vector<LinkedViewKey>{ roomFront });
    // (b) Beside the arch, inside its thickness, looking along it: no view, a thin frame.
    EXPECT_TRUE(ViewsFrom(resolved, Eye(Vec3d{ 6.0f, 1.7f, -8.0f }, 90.0f)).empty());
    // (c) Behind it, looking back towards the start: no view, courtyard through the arch.
    EXPECT_TRUE(ViewsFrom(resolved, Eye(Vec3d{ 0.0f, 1.7f, -14.5f }, 180.0f)).empty());
    // (d) Facing the turning arch: the hall through it, and only that view.
    EXPECT_EQ(ViewsFrom(resolved, Eye(Vec3d{ 11.0f, 1.7f, -1.0f }, 0.0f)), std::vector<LinkedViewKey>{ turning });
    // (e) In the room, a few steps in from its aperture, looking back: the courtyard through it.
    EXPECT_EQ(ViewsFrom(resolved, Eye(Vec3d{ 200.0f, 1.7f, 2.0f }, 180.0f)), std::vector<LinkedViewKey>{ roomBack });
}

// Three ends ask for a view from the courtyard here, one more than the default cap:
// both arches and, 210 m east and seen nearly edge-on, the room's far end, which the
// room's own walls hide. With the brushes as level collision it is proven hidden and
// is the one drawn flat.
TEST(PortalDemoWorld, TheRankingStillsFarRoomEndIsHiddenBehindTheRoomsWalls)
{
    DemoWorld demo;
    ResolvedDemo resolved(demo);
    World& world = resolved.Runtime.Entities();
    const StoragePartitionId zone = resolved.Runtime.FindZone(demo.Zones.front())->Partition;
    PhysicsWorld physics;
    for (const Aabb3d& brush : BrushBoxes())
    {
        BodyDesc body;
        body.Shape = CollisionShape::MakeBox((brush.Max - brush.Min) * 0.5f);
        body.Position = (brush.Min + brush.Max) * 0.5f;
        body.Motion = BodyMotion::Static;
        body.Layer = CollisionLayer::Static;
        body.UserData = PackEntity(world.CreateEntity(zone));
        (void)physics.AddBody(body);
    }
    StoragePartitionSet visible;
    visible.Add(PersistentStoragePartition);
    visible.Add(zone);
    const RenderQueue seen;
    const PhysicsQueries queries(physics);

    LinkedViewSelection selection;
    selection.Select(resolved.Resolved.Active(), resolved.Resolved.Waiting(), Eye(Vec3d{ -10.0f, 1.7f, 5.0f }, -64.0f),
                     LinkedViewSettings{ .MaxViews = 2 }, {},
                     ApertureOcclusionInputs{ .Physics = &queries,
                                              .Entities = &world,
                                              .Visible = &visible,
                                              .Seen = &seen,
                                              .Extent = RenderExtent{ 1280, 720 } });
    ASSERT_EQ(selection.Requests().size(), 3u);
    ASSERT_EQ(selection.OverCap().size(), 1u);
    EXPECT_EQ(selection.OverCap()[0].Key, (LinkedViewKey{ kRoomLink, DockSide::B }));
    EXPECT_TRUE(selection.OverCap()[0].Hidden);
    for (const LinkedViewRequest& request : selection.Chosen())
        EXPECT_FALSE(request.Hidden) << request.Key.Link.Value;
}
