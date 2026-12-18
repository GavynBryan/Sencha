// The portal demo world (templates/fps/assets/portal_demo.sworld) as authored:
// its links validate and keep up, every aperture is crossed walking in,
// both links resolve Active, and the camera poses the demo's stills use
// (docs/renderer/linked-views.md, "Demo") see what the doc says they see.

#include "AuthoredLinkWorld.h"

#include "../runtime/LinkedViewTestScene.h"

#include <ecs/WorldComponentSchema.h>
#include <render/LinkedViewSelection.h>
#include <world/RuntimeComponentSchema.h>
#include <world/RuntimeWorld.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/serialization/SceneSerializer.h>
#include <zone/ResolvedLinks.h>
#include <zone/ZonePackageImporter.h>

#include <gtest/gtest.h>

#include <cstdlib>
#include <string>
#include <vector>

using namespace AuthoredLinkWorldTest;
using namespace LinkedViewTestScene;

namespace
{
constexpr LinkId kRoomLink{ 0x70d7a1e5e0000001 };
constexpr LinkId kTurningLink{ 0x70d7a1e5e0000002 };

struct DemoWorld : AuthoredLinkWorld
{
    DemoWorld()
        : AuthoredLinkWorld("portal_demo")
    {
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
        demo.AddLinksTo(links);
        ZoneImportError error;
        EXPECT_TRUE(ImportPackageIntoPartition(Runtime.Entities(), Schema, links, PersistentStoragePartition,
                                               ZoneStateScope{}, &error))
            << error.Message;

        EntityBuildPackage zone;
        demo.AddAperturesTo(zone);
        const ZoneParticipation played{ .Visible = true, .Physics = true, .Logic = true, .Audio = true };
        EXPECT_TRUE(ImportZonePackage(Runtime, Schema, demo.Zones.front(), zone, played, &error)) << error.Message;
        Runtime.FlushLifecycleRequests();
        (void)Runtime.BeginResidencyProcessing();
        Runtime.FinalizeResidencyProcessing();
        Resolved.Update(Runtime);
    }
};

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
    demo.ExpectLinksValidate();
}

// Walking straight into each aperture a link lets a traveller into, from a
// little in front of it on the floor, crosses and walks on out of the far end
// against the demo's brushes, each a static box.
TEST(PortalDemoWorld, EveryApertureIsCrossedWalkingIn)
{
    DemoWorld demo;
    std::size_t walked = 0;
    for (const AuthoredLinkCookInput& authored : demo.Links)
        for (const DockSide entered : { DockSide::A, DockSide::B })
        {
            if (!LetsTravellerIn(entered, authored.Link.Directions))
                continue;
            LinkCrossingTest::LinkCrossingHost host;
            demo.StandUpIn(host);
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

// Skipped unless SENCHA_PORTAL_DEMO_BENCH_OUT names the JSON to write
// (docs/physics/local-collision.md, "Cost").
TEST(PortalDemoWorldBench, Generate)
{
    const char* out = std::getenv("SENCHA_PORTAL_DEMO_BENCH_OUT");
    if (out == nullptr)
        GTEST_SKIP() << "set SENCHA_PORTAL_DEMO_BENCH_OUT to record the portal demo's local collision build bench";
    RecordLocalCollisionBuilds("portal_demo", out, Bench::RepsFromEnvironment("SENCHA_PORTAL_DEMO_BENCH_REPS", 12));
}
