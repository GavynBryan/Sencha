#include "FpsApproachWalk.h"

#include "../support/AngleBetween.h"

#include <app/RuntimeContent.h>
#include <app/VocabularyCommands.h>
#include <camera/PresentedFrame.h>
#include <core/json/JsonParser.h>
#include <physics/VehicleDefinition.h>
#include <physics/components/Collider.h>
#include <physics/components/RigidBody.h>
#include <physics/components/Vehicle.h>
#include <physics/components/VehicleControls.h>
#include <seat/Seat.h>
#include <world/GravityFrame.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/identity/PersistentIdMint.h>
#include <world/transform/PresentationPose.h>
#include <zone/ResolvedLinks.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

// docs/gameplay/seats.md, "Whose gravity": in a car through the doorway onto the wall of
// templates/fps/assets/carried_doorway.sworld, seen through the template's own camera, and out of it on the wall.
#if !defined(TEST_FPS_MODULE_PATH)
TEST(FpsDrivenDoorway, RequiresTheFpsModule)
{
    GTEST_SKIP() << "fps is not in SENCHA_BUILD_TEMPLATES";
}
#else
using namespace FpsApproachWalk;

namespace
{
    constexpr std::string_view kCarDefinition = "asset://test/driven_doorway_car.sdata";
    constexpr std::string_view kCarData = R"({ "wheeled": { "axles": [
        { "forward": 1.4, "height": -0.2, "spacing": 1.5, "steer": 28 },
        { "forward": -1.4, "height": -0.2, "spacing": 1.5, "handbrake": 4000, "drive": {} } ] } })";
    constexpr float kStanding = 0.92f;
    constexpr int kWithoutWorkers = 0;
    constexpr float kEastWall = 10.0f;
    const Vec3d kOffTheEastWall(-1.0f, 0.0f, 0.0f);

    // How a frame's picture was turned from how the car stood as it was drawn.
    struct SeenFromTheCar
    {
        std::uint32_t Links = 0; // that the driver is drawn past
        Quatf View;
    };

    struct DrivenCarProbe
    {
        static constexpr int kSettleTicks = 60;
        static constexpr int kStopTicks = 90;
        static constexpr int kStandTicks = 60;
        static constexpr float kStopsAt = 4.0f; // up the wall

        Engine* Host = nullptr;
        EntityId Car;
        EntityId Seat;
        int TicksHere = 0;
        int TicksStopped = 0;
        int TicksOut = 0;
        int Frames = 0;
        std::uint32_t LinksAtFirst = 0;
        std::vector<SeenFromTheCar> Seen;
        Vec3d DriversUp;
        Vec3d CarsUp;
        Transform3f StoodAtLast;
        std::vector<Vec3d> Drove; // the driver, each tick
        SupportKind SupportAtLast = SupportKind::None;

        void PostFixed(PostFixedContext& ctx)
        {
            World& world = ctx.Entities;
            const World& reader = world;
            const EntityId pawn = LocalControlSubjectOf(world);
            if (!pawn.IsValid() || reader.TryGetIfRegistered<SupportState>(pawn) == nullptr)
                return;
            if (!Car.IsValid())
            {
                if (reader.TryGet<SupportState>(pawn)->Kind == SupportKind::Stable)
                    PutCarBefore(world, pawn);
                return;
            }
            if (++TicksHere == kSettleTicks)
                Run({ "seat.enter", "occupant=@me", "seat=" + Named(reader, Seat) });
            if (TicksHere == kSettleTicks + 2)
                LinksAtFirst = RelocationSerialOf(reader, pawn);
            if (TicksHere < kSettleTicks + 2)
                return;
            const bool isUpTheWall =
                !FallsAsTheWorldDoes(reader, Car) && reader.TryGet<LocalTransform>(Car)->Value.Position.Y > kStopsAt;
            TicksStopped += isUpTheWall || TicksStopped > 0 ? 1 : 0;
            constexpr VehicleControls kStop{ .Brake = 1.0f, .Handbrake = 1.0f };
            constexpr VehicleControls kSlowly{ .Throttle = 0.15f };
            *world.TryGet<VehicleControls>(Car) = TicksStopped > 0 ? kStop : kSlowly;
            if (TicksStopped == kStopTicks)
            {
                DriversUp = UpOf(reader, pawn);
                CarsUp = UpOf(reader, Car);
                Run({ "seat.leave", "occupant=@me" });
            }
            TicksOut += TicksStopped > kStopTicks ? 1 : 0;
            Drove.push_back(reader.TryGet<LocalTransform>(pawn)->Value.Position);
            StoodAtLast = reader.TryGet<LocalTransform>(pawn)->Value;
            SupportAtLast = reader.TryGet<SupportState>(pawn)->Kind;
        }

        // Ahead of the pawn, headed for the doorway as they are.
        void PutCarBefore(World& world, EntityId pawn)
        {
            DataAssetCache& data = Host->Content().Assets().DataAssets;
            const DataAssetCompileResult compiled = CompileVehicleDefinition(*JsonParse(kCarData));
            ASSERT_TRUE(compiled.Error.empty()) << compiled.Error;
            const DataAssetHandle definition =
                data.Register(kCarDefinition, std::string(kVehicleDefinitionType), compiled.Value);
            const Vec3d at = std::as_const(world).TryGet<LocalTransform>(pawn)->Value.Position;
            const StoragePartitionId zone = world.GetEntityPartition(pawn);
            Car = Put(world, zone, Vec3d(at.X, 0.9f, at.Z - 3.2f));
            world.AddComponent<Collider>(Car, Collider{ CollisionShape::MakeBox(Vec3d(0.85f, 0.3f, 1.9f)) });
            world.AddComponent<RigidBody>(Car, RigidBody{ .Motion = BodyMotion::Dynamic, .Mass = 1200.0f });
            world.AddComponent<Vehicle>(Car, Vehicle{ definition });
            Seat = Put(world, zone, Vec3d(0.0f, 0.5f, -0.6f));
            world.AddComponent<Parent>(Seat, Parent{ Car });
            world.AddComponent<::Seat>(Seat, ::Seat{ .Drives = true });
        }
        static EntityId Put(World& world, StoragePartitionId zone, const Vec3d& at)
        {
            const Transform3f pose(at, Quatf::Identity(), Vec3d::One());
            const EntityId entity = world.CreateEntity(zone);
            world.AddComponent<LocalTransform>(entity, LocalTransform{ pose });
            world.AddComponent<WorldTransform>(entity, WorldTransform{ pose });
            world.AddComponent<PersistentIdComponent>(entity, PersistentIdComponent{ MintRuntimePersistentId(world) });
            return entity;
        }
        static std::string Named(const World& world, EntityId entity)
        {
            return PersistentEntityIdToString(world.TryGet<PersistentIdComponent>(entity)->Id);
        }

        void Run(const std::vector<std::string>& verb)
        {
            const ConsoleResult answer = RunVerbCommand({ .Entities = Host->World().Entities(),
                                                          .Verbs = Host->TryVerbs(),
                                                          .Queries = Host->TryAuthoredQueries() },
                                                        verb);
            EXPECT_TRUE(answer.Succeeded())
                << verb.front() << ": " << (answer.Output.empty() ? "" : answer.Output[0].Text);
        }

        void FrameUpdate(FrameUpdateContext& ctx)
        {
            Press(ctx.Input, Hands{});
            if (TicksOut > kStandTicks || ++Frames > 20000)
                Host->RequestExit();
        }

        void EndFrame(EndFrameContext& ctx)
        {
            if (TicksHere <= kSettleTicks + 2 || TicksStopped >= kStopTicks)
                return;
            const World& world = ctx.Entities;
            const PresentedFrame& frame =
                PublishPresentedFrame(ctx.Entities, ctx.Runtime.GetSimulationClock(), ctx.Presentation,
                                      RenderExtent{ 1280, 720 }, ctx.Partitions);
            if (!frame.Valid)
                return;
            const double alpha = ctx.Presentation.Alpha;
            const std::uint32_t links = PresentationSampleOf(world, LocalControlSubjectOf(world), alpha).Serial;
            const Quatf car = PlacedPoseOf(world, Car, alpha).Rotation;
            // The car is drawn past the doorway a while after its driver.
            const Quatf asStraight = car.Conjugate() * frame.Placed.Rotation;
            const Quatf asThrough = (OntoTheWall(world).Rotation * car).Conjugate() * frame.Placed.Rotation;
            const auto turned = [](const Quatf& view) { return AngleBetween(view, Quatf::Identity()); };
            Seen.push_back({ links - LinksAtFirst, turned(asStraight) < turned(asThrough) ? asStraight : asThrough });
        }
        static const Transform3f& OntoTheWall(const World& world)
        {
            const auto links = ActiveLinksOf(world);
            return std::ranges::find_if(links, [](const ResolvedLink& link) {
                       return std::abs(link.FrameA.Normal.Y) < 0.5f;
                   })->AToB;
        }
    };

    DrivenCarProbe DrivenWith(int workers)
    {
        DrivenCarProbe seen;
        RunFpsLevel<DrivenCarProbe>(
            LevelReference{ .Kind = LevelKind::World, .Name = "carried_doorway" }, kFramesPerSecond,
            [](DrivenCarProbe&) {}, [&](const DrivenCarProbe& probe) { seen = probe; }, workers);
        return seen;
    }
}

TEST(FpsDrivenDoorway, ACarDrivesOntoTheWallWithItsDriverWhoSeesNothingTiltAndGetsOutThereWhateverTheWorkerCount)
{
    const DrivenCarProbe drove = DrivenWith(kWithoutWorkers);
    ASSERT_GT(drove.TicksOut, DrivenCarProbe::kStandTicks) << "it got there";
    EXPECT_EQ(drove.CarsUp, kOffTheEastWall);
    EXPECT_EQ(drove.DriversUp, kOffTheEastWall);
    ASSERT_FALSE(drove.Seen.empty());
    EXPECT_EQ(drove.Seen.back().Links, 1u);
    for (std::size_t frame = 0; frame < drove.Seen.size(); ++frame)
    {
        ASSERT_LT(AngleBetween(drove.Seen[frame].View, Quatf::Identity()), 0.03f)
            << "frame " << frame << ", " << drove.Seen[frame].Links;
    }

    EXPECT_EQ(drove.SupportAtLast, SupportKind::Stable);
    EXPECT_NEAR(kEastWall - drove.StoodAtLast.Position.X, kStanding, 0.03f) << "on the wall";
    EXPECT_LT((drove.StoodAtLast.Rotation.RotateVector(Vec3d::Up()) - kOffTheEastWall).Magnitude(), 1.0e-3f);

    const DrivenCarProbe parallel = DrivenWith(4);
    EXPECT_EQ(parallel.Drove, drove.Drove);
}
#endif
