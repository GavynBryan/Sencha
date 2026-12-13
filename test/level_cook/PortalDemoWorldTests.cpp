// The portal demo world (templates/fps/assets/portal_demo.sworld) as authored:
// its links validate and keep up, every aperture is crossed walking in,
// both links resolve Active, and the camera poses the demo's stills use
// (docs/renderer/linked-views.md, "Demo") see what the doc says they see.

#include "../physics/LinkCrossingHost.h"
#include "../runtime/LinkedViewTestScene.h"
#include "../support/BenchRecorder.h"

#include "document/DocumentSerialization.h"
#include "document/LinkCook.h"
#include "document/WorldDocument.h"

#include "ArenaComponents.h"

#include <core/json/JsonParser.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/WorldComponentSchema.h>
#include <math/geometry/3d/Aabb3d.h>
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
#include <zone/WorldPartitionManifest.h>
#include <zone/WorldTopologyCook.h>
#include <zone/ZonePackageImporter.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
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
            CollectAuthoredApertures(document, zone, Apertures);
        });
    }
};

void AddApertures(EntityBuildPackage& zone, const DemoWorld& demo)
{
    for (const AuthoredApertureCookInput& aperture : demo.Apertures)
    {
        const PackageEntityId entity = zone.CreateEntity();
        EXPECT_TRUE(zone.AddComponent<PersistentIdComponent>(entity, { aperture.Id }));
        EXPECT_TRUE(zone.SetPersistentId(entity, aperture.Id));
        EXPECT_TRUE(zone.AddComponent<LocalTransform>(entity, LocalTransform{ aperture.Transform }));
        EXPECT_TRUE(zone.AddComponent<LinkAperture>(entity, aperture.Aperture));
    }
}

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
        AddApertures(zone, demo);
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

// Walking straight into each aperture a link lets a traveller into, from a
// little in front of it on the floor, crosses and walks on out of the far end
// against the demo's brushes, each a static box.
TEST(PortalDemoWorld, EveryApertureIsCrossedWalkingIn)
{
    DemoWorld demo;
    const std::vector<Aabb3d> brushes = BrushBoxes();
    ASSERT_FALSE(brushes.empty());
    std::size_t walked = 0;
    for (const AuthoredLinkCookInput& authored : demo.Links)
        for (const DockSide entered : { DockSide::A, DockSide::B })
        {
            if (!LetsTravellerIn(entered, authored.Link.Directions))
                continue;
            LinkCrossingTest::LinkCrossingHost host;
            for (const Aabb3d& brush : brushes)
                (void)LinkCrossingTest::AddStaticBox(host.Physics, brush.HalfExtent(), brush.Center());
            EntityBuildPackage zone;
            AddApertures(zone, demo);
            host.Import(demo.Zones.front(), zone);
            EntityBuildPackage links;
            for (const AuthoredLinkCookInput& link : demo.Links)
                EXPECT_TRUE(links.AddComponent<WorldLink>(links.CreateEntity(), link.Link));
            host.ImportLinks(links);
            const ResolvedLink* link = host.Runtime.Entities().GetResource<ResolvedLinks>().Find(authored.Link.Id);
            ASSERT_NE(link, nullptr);
            const ApertureFrame& frame = entered == DockSide::A ? link->FrameA : link->FrameB;

            host.Movers.RecordSweeps(true);
            const Vec3d start = frame.Origin + frame.Normal * 1.5f - frame.Up * (frame.HalfExtents.Y - 1.0f);
            const EntityId walker = host.Character(start, PersistentStoragePartition);
            const Vec3d inwards = frame.Normal * -3.0f;
            const Vec3d down(0.0f, -2.0f, 0.0f);
            for (int tick = 0; tick < 150; ++tick)
            {
                const bool crossed = RelocationSerialOf(host.Runtime.Entities(), walker) > 0;
                const Vec3d ahead = crossed ? MappingFrom(*link, entered).Rotation.RotateVector(inwards) : inwards;
                host.Tick(walker, ahead + down);
            }
            ++walked;
            EXPECT_EQ(RelocationSerialOf(host.Runtime.Entities(), walker), 1u)
                << "link " << authored.Link.Id.Value << " side " << static_cast<int>(entered) << " stopped at ("
                << host.Centre(walker).X << ", " << host.Centre(walker).Y << ", " << host.Centre(walker).Z << ")";
            EXPECT_EQ(host.Runtime.Entities().TryGet<LinkCrossing>(walker)->Phase, CrossingPhase::Clear)
                << "link " << authored.Link.Id.Value << " side " << static_cast<int>(entered);
        }
    EXPECT_EQ(walked, 4u);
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

// Times the demo's local collision builds, both links at once, the figure the
// doc's cost table quotes (docs/physics/local-collision.md, "Cost"). Skipped
// unless SENCHA_PORTAL_DEMO_BENCH_OUT names the JSON to write; the numbers mean
// something only from an optimized build:
//   cmake --build build-profile --target level_cook_tests
//   SENCHA_PORTAL_DEMO_BENCH_OUT=/tmp/portal_demo.json
//   build-profile/test/level_cook_tests --gtest_filter=PortalDemoWorldBench.Generate
TEST(PortalDemoWorldBench, Generate)
{
    const char* out = std::getenv("SENCHA_PORTAL_DEMO_BENCH_OUT");
    if (out == nullptr)
        GTEST_SKIP() << "set SENCHA_PORTAL_DEMO_BENCH_OUT to record the portal demo's local collision build bench";
    DemoWorld demo;
    LinkCrossingTest::LinkCrossingHost host;
    for (const Aabb3d& brush : BrushBoxes())
        (void)LinkCrossingTest::AddStaticBox(host.Physics, brush.HalfExtent(), brush.Center());
    EntityBuildPackage zone;
    AddApertures(zone, demo);
    host.Import(demo.Zones.front(), zone);
    EntityBuildPackage links;
    for (const AuthoredLinkCookInput& link : demo.Links)
        EXPECT_TRUE(links.AddComponent<WorldLink>(links.CreateEntity(), link.Link));
    host.ImportLinks(links);

    const Aabb3d everywhere(Vec3d(-1.0e4f, -1.0e4f, -1.0e4f), Vec3d(1.0e4f, 1.0e4f, 1.0e4f));
    Bench::Recorder recorder;
    std::vector<double> milliseconds;
    for (int rep = 0; rep < Bench::RepsFromEnvironment("SENCHA_PORTAL_DEMO_BENCH_REPS", 12); ++rep)
    {
        host.Sets.MarkStale(everywhere);
        const auto start = Bench::Clock::now();
        const std::span<const LocalCollisionSets::BuildOutcome> built = host.Sets.BuildPending();
        milliseconds.push_back(Bench::MillisecondsSince(start));
        ASSERT_EQ(built.size(), 2u);
        for (std::size_t index = 0; index < built.size(); ++index)
        {
            ASSERT_TRUE(built[index].Built) << "a benchmark that dropped work is a failed run";
            if (rep == 0)
                recorder.Record("demo.link_" + std::to_string(index) + ".triangles", "count",
                                static_cast<double>(built[index].Triangles));
        }
    }
    recorder.Record("demo.both_links.build_median", "ms", Bench::Median(milliseconds));
    recorder.Record("demo.both_links.build_max", "ms", *std::ranges::max_element(milliseconds));
    const std::filesystem::path json(out);
    EXPECT_TRUE(recorder.WriteJson(json));
    EXPECT_TRUE(recorder.WriteCsv(std::filesystem::path(json).replace_extension(".csv")));
}
