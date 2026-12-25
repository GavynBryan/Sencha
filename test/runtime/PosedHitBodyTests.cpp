// Shots strike the parts of a posed character where the pose has them, and its capsule whenever there are no parts:
// on every tick one of the two, never both (docs/gameplay/anatomy.md).

#include "PosedFigures.h"

#include "../net/StubPrefabSpawner.h"

#include <anim/AnimPosePool.h>
#include <core/logging/ILogSink.h>
#include <effects/EffectRegistry.h>
#include <physics/BodyPrimitives.h>
#include <physics/CollisionProfiles.h>
#include <physics/components/CharacterMoverSuspended.h>
#include <projectile/Projectile.h>
#include <projectile/ProjectileState.h>
#include <projectile/ProjectileSystem.h>
#include <world/relocation/Relocation.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <tuple>

using namespace PosedFigures;

namespace
{
constexpr StoragePartitionId kZone{ 1 };

ZoneResidencyChange ZoneLosingPhysics(ZoneResidencyChangeKind kind)
{
    ZoneResidencyChange change;
    change.Kind = kind;
    change.Partition = kZone;
    change.Previous = { .Physics = true, .Logic = true };
    return change;
}
const ZoneResidencyChange kPhysicsStops = ZoneLosingPhysics(ZoneResidencyChangeKind::ParticipationChanged);
const ZoneResidencyChange kUnloading = ZoneLosingPhysics(ZoneResidencyChangeKind::Detaching);

// What the anatomy says, once for each time it says something else.
struct AnatomyLines final : ILogSink
{
    std::vector<std::string>& Lines;
    explicit AnatomyLines(std::vector<std::string>& lines) : Lines(lines) {}
    void Write(const LogRecord& record) override
    {
        if (record.Message.find("anatomy.") != std::string::npos)
            Lines.emplace_back(record.Message);
    }
};

// Bodies far below until there is no room for another. Whoever has it may take some away.
std::vector<PhysicsBodyId> FillTheWorld(PhysicsWorld& simulation)
{
    BodyDesc filler;
    filler.Shape = CollisionShape::MakeSphere(0.1f);
    filler.Position = Vec3d(0.0f, -100.0f, 0.0f);
    filler.Layer = CollisionLayer::Static;
    std::vector<PhysicsBodyId> filling;
    for (PhysicsBodyId body = simulation.AddBody(filler); body.IsValid(); body = simulation.AddBody(filler))
        filling.push_back(body);
    return filling;
}

void FreeOne(PhysicsWorld& simulation, std::vector<PhysicsBodyId>& filling)
{
    simulation.RemoveBody(filling.back());
    filling.pop_back();
}

// The capsule's own body and the parts'.
constexpr std::uint32_t kBodiesOfOne = 2;

// Where every primitive of every body is, in a fixed order.
std::vector<std::tuple<float, float, float, float, float>> WhatShotsMeet(Fixture& scene)
{
    std::vector<BodyPrimitive> found;
    CollectBodyPrimitives(scene.Simulation(), Aabb3d(Vec3d(-1e4f, -1e4f, -1e4f), Vec3d(1e4f, 1e4f, 1e4f)), found);
    std::vector<std::tuple<float, float, float, float, float>> places;
    for (const BodyPrimitive& primitive : found)
        if ((primitive.Collision.Meets & CollisionChannels::Shot) != 0)
            places.emplace_back(primitive.Shape.Center.X, primitive.Shape.Center.Y, primitive.Shape.Center.Z,
                                primitive.Shape.Orientation.X, primitive.Shape.Radius);
    std::ranges::sort(places);
    return places;
}

// A bolt flown by the projectile system from `from` along +X or +Z until it stops.
struct Archer
{
    explicit Archer(Fixture& scene, float radius)
        : Scene(scene)
        , System(scene.Entities, ProjectileSystem::Services{ .Physics = &scene.Simulation(), .Prefabs = &Prefabs })
    {
        scene.Entities.AddResource<EffectRegistry>();
        Prefabs.Register(Bolt, [radius](World& world, StoragePartitionId partition) {
            const EntityId root = world.CreateEntity(partition);
            world.AddComponent(root, LocalTransform{});
            world.AddComponent(root, WorldTransform{});
            Projectile bolt;
            bolt.Speed = 60.0f;
            bolt.Radius = radius;
            bolt.Lifetime = 1.0f;
            world.AddComponent(root, bolt);
            return std::vector<EntityId>{ root };
        });
        Self = scene.Place(Vec3d(0.0f, 50.0f, 0.0f));
    }

    std::optional<ProjectileStop> Shoot(const Vec3d& from, const Vec3d& direction)
    {
        const EntityId bolt = System.Launch({ .Prefab = Bolt, .Instigator = Self, .Origin = from, .Direction = direction,
                                              .Tick = Scene.Now });
        EXPECT_TRUE(bolt.IsValid());
        for (int i = 0; i < 70; ++i, ++Scene.Now)
        {
            FixedLogicContext logic{ .Config = Scene.Config, .Runtime = Scene.Runtime,
                                     .Time = { .DeltaSeconds = Fixture::kTick, .TickIndex = Scene.Now },
                                     .Entities = Scene.Entities, .Partitions = Scene.Partitions };
            System.FixedLogic(logic);
            if (const ProjectileStop* stop = Scene.Entities.GetResource<ProjectileStops>().Find(bolt))
                return *stop;
        }
        return std::nullopt;
    }

    static constexpr AssetId Bolt{ 0xB0170001ull };
    Fixture& Scene;
    StubPrefabSpawner Prefabs;
    ProjectileSystem System;
    EntityId Self;
};
} // namespace

TEST(PosedHitBody, AHeadALungeCarriesOutOfTheCapsuleIsStruckWhereItIs)
{
    Fixture scene;
    const EntityId someone = scene.Figure();
    scene.RunTicks(10);
    EXPECT_EQ(scene.ShotAt(kHead).Region, scene.Tag("test.region.head"));
    EXPECT_FALSE(scene.ShotAt(kLungedHead).Hit);

    scene.Lunge(someone);
    scene.RunTicks(30);
    const RaycastHit shot = scene.ShotAt(kLungedHead);
    ASSERT_TRUE(shot.Hit);
    EXPECT_EQ(shot.Entity, someone);
    EXPECT_EQ(shot.Region, scene.Tag("test.region.head"));
    EXPECT_NEAR(shot.Point.X, 0.12f, 0.01f) << "on the head's own surface";
    const ShapeSweepHit ball = scene.BallAt(kLungedHead);
    ASSERT_TRUE(ball.Hit);
    EXPECT_EQ(ball.Region, scene.Tag("test.region.head"));
    EXPECT_FALSE(scene.ShotAt(kHead).Hit) << "where the head was";
}

TEST(PosedHitBody, AProjectileStopsAtAHeadOutsideTheCapsuleAndPassesBetweenTheLegs)
{
    for (const float radius : { 0.0f, 0.03f })
    {
        Fixture scene;
        const EntityId someone = scene.Figure();
        Archer archer(scene, radius);
        scene.Lunge(someone);
        scene.RunTicks(30);

        const std::optional<ProjectileStop> struck =
            archer.Shoot(kLungedHead + Vec3d(-5.0f, 0.0f, 0.0f), Vec3d(1.0f, 0.0f, 0.0f));
        ASSERT_TRUE(struck);
        EXPECT_EQ(archer.System.Strikes(), 1u) << "radius " << radius;
        EXPECT_NEAR(struck->Point.X, -0.12f - radius, 0.01f) << "where the bolt's middle was";

        const std::optional<ProjectileStop> passed =
            archer.Shoot(kBetweenTheLegs + Vec3d(0.0f, 0.0f, 5.0f), Vec3d(0.0f, 0.0f, -1.0f));
        ASSERT_TRUE(passed);
        EXPECT_EQ(passed->Kind, ProjectileStopKind::Expired);
        EXPECT_EQ(archer.System.Strikes(), 1u) << "it went on between them";
    }
}

TEST(PosedHitBody, OneOfTheCapsuleAndThePartsIsStruckWhileTheRigLoadsAndEverAfter)
{
    Fixture scene;
    const EntityId someone = scene.Figure();
    scene.Entities.TryGet<AnimRig>(someone)->Rig = {};
    scene.RunTicks(1);
    scene.AfterEachPhase = [&] { scene.ExpectOneAnswer(); };
    scene.RunTicks(5);
    EXPECT_TRUE(scene.CapsuleIsStruck(Vec3d::Zero()));

    scene.Entities.TryGet<AnimRig>(someone)->Rig = scene.Rig;
    scene.RunTicks(1);
    EXPECT_TRUE(scene.PartsAreStruck(Vec3d::Zero())) << "from the first tick there is a pose";
    scene.RunTicks(5);
}

TEST(PosedHitBody, AMoverMadeAgainIsNoGap)
{
    Fixture scene;
    const EntityId someone = scene.Figure();
    scene.RunTicks(3);
    scene.AfterEachPhase = [&] { scene.ExpectOneAnswer(); };
    const PhysicsBodyId before = scene.Step->GetCharacterMovers().BodyOf(scene.Entities, someone);

    scene.Step->GetCharacterMovers().EvictPartition(scene.Entities, PersistentStoragePartition);
    scene.RunTicks(3);
    const PhysicsBodyId after = scene.Step->GetCharacterMovers().BodyOf(scene.Entities, someone);
    EXPECT_NE(before, after);
    EXPECT_TRUE(scene.PartsAreStruck(Vec3d::Zero()));
    EXPECT_EQ(scene.Simulation().GetCollisionFilter(after).Meets, kCharacterCollision.Meets & ~CollisionChannels::Shot)
        << "what else the capsule meets is not changed";
}

TEST(PosedHitBody, NothingIsLeftWhenTheCharacterItsAnatomyOrItsZoneGoes)
{
    struct Going
    {
        const char* Name;
        std::function<void(Fixture&, EntityId)> Go;
        std::uint32_t BodiesLeft = 0;
        bool CapsuleStruck = false;
    };
    const Going cases[] = {
        { "destroyed", [](Fixture& scene, EntityId someone) { scene.Entities.DestroyEntity(someone); } },
        { "a rig with no anatomy",
          [](Fixture& scene, EntityId) { scene.Reload(kRigPath, kAnimRigType, Fixture::RigJson(false)); }, 1, true },
        { "no rig", [](Fixture& scene, EntityId someone) { scene.Entities.RemoveComponent<AnimRig>(someone); }, 1, true },
        { "a zone with no physics",
          [](Fixture& scene, EntityId) {
              scene.Change(kPhysicsStops);
              EXPECT_EQ(scene.Simulation().BodyCount(), 0u) << "at once, before the tick's shots";
              scene.Partitions.Remove(kZone);
          } },
        { "a zone unloaded",
          [](Fixture& scene, EntityId) {
              scene.Change(kUnloading);
              scene.Partitions.Remove(kZone);
              (void)scene.Entities.DestroyPartition(kZone);
          } },
    };
    for (const Going& going : cases)
    {
        SCOPED_TRACE(going.Name);
        Fixture scene;
        scene.Partitions.Add(kZone);
        const EntityId someone = scene.Figure(Vec3d::Zero(), kZone);
        scene.RunTicks(3);
        ASSERT_EQ(scene.Simulation().BodyCount(), kBodiesOfOne);
        going.Go(scene, someone);
        scene.RunTicks(2);
        EXPECT_EQ(scene.Simulation().BodyCount(), going.BodiesLeft);
        EXPECT_EQ(scene.CapsuleIsStruck(Vec3d::Zero()), going.CapsuleStruck);
    }
}

TEST(PosedHitBody, ARigTakenAwayInAZoneWithNoLogicGivesTheCapsuleBack)
{
    Fixture scene;
    scene.Partitions.Add(kZone);
    const EntityId someone = scene.Figure(Vec3d::Zero(), kZone);
    scene.RunTicks(3);
    scene.WithoutLogic.Add(kZone);
    scene.RunTicks(2);
    EXPECT_TRUE(scene.PartsAreStruck(Vec3d::Zero())) << "held where they were";

    scene.Entities.RemoveComponent<AnimRig>(someone);
    scene.RunTicks(2);
    EXPECT_EQ(scene.Simulation().BodyCount(), 1u);
    EXPECT_TRUE(scene.CapsuleIsStruck(Vec3d::Zero()));
}

TEST(PosedHitBody, AZoneThatComesBackHasItsPartsAgain)
{
    Fixture scene;
    scene.Partitions.Add(kZone);
    (void)scene.Figure(Vec3d::Zero(), kZone);
    scene.RunTicks(3);
    scene.Change(kPhysicsStops);
    scene.Partitions.Remove(kZone);
    scene.RunTicks(2);
    EXPECT_EQ(scene.Simulation().BodyCount(), 0u);
    scene.Partitions.Add(kZone);
    scene.RunTicks(1);
    EXPECT_EQ(scene.Simulation().BodyCount(), kBodiesOfOne);
    scene.ExpectOneAnswer();
    EXPECT_TRUE(scene.PartsAreStruck(Vec3d::Zero()));
}

TEST(PosedHitBody, AnAnatomyLoadedAgainWithFewerPartsIsWhatIsStruck)
{
    Fixture scene;
    (void)scene.Figure();
    scene.RunTicks(3);
    ASSERT_TRUE(scene.ShotAlongZ(kLeftLeg).Hit);
    scene.Reload(kAnatomyPath, kAnatomyType, R"({ "skeleton": "asset://figure/figure.sskel", "parts": [
        { "name": "chest", "bone": "chest", "region": "test.region.torso",
          "shapes": [ { "type": "capsule", "radius": 0.2, "half_height": 0.1 } ] } ] })");
    scene.AfterEachPhase = [&] { scene.ExpectOneAnswer(); };
    scene.RunTicks(2);
    EXPECT_EQ(scene.Simulation().BodyCount(), kBodiesOfOne);
    EXPECT_FALSE(scene.ShotAlongZ(kLeftLeg).Hit);
    EXPECT_FALSE(scene.ShotAt(kHead).Hit);
    EXPECT_TRUE(scene.PartsAreStruck(Vec3d::Zero()));
}

TEST(PosedHitBody, TheSamePartsAreInTheSamePlacesWithOrWithoutAWindowForAnyWorkerCount)
{
    const auto record = [](bool draws, std::uint32_t workers) {
        Fixture scene(draws, workers);
        std::vector<EntityId> crowd;
        for (int i = 0; i < 40; ++i)
        {
            crowd.push_back(scene.Figure(Vec3d(static_cast<float>(i) * 3.0f, 0.0f, 0.0f)));
            if (draws)
                scene.Entities.AddComponent(crowd.back(), AnimDrawnPoseConsumer{});
        }
        std::vector<std::vector<std::tuple<float, float, float, float, float>>> ticks;
        for (int tick = 0; tick < 60; ++tick)
        {
            for (std::size_t i = 0; i < crowd.size(); ++i)
                scene.Lunge(crowd[i], ((tick + static_cast<int>(i) * 7) / 12) % 2 == 0);
            scene.RunTicks(1);
            ticks.push_back(WhatShotsMeet(scene));
        }
        return ticks;
    };
    const auto windowless = record(false, 0);
    ASSERT_EQ(windowless.back().size(), 40u * 4u);
    EXPECT_NE(windowless[5], windowless[40]) << "the crowd moves";
    EXPECT_EQ(record(false, 7), windowless);
    EXPECT_EQ(record(true, 0), windowless);
    EXPECT_EQ(record(true, 7), windowless);
}

TEST(PosedHitBody, ACharacterWithNoCapsuleIsStruckOnItsParts)
{
    Fixture scene;
    const EntityId someone = scene.Place(Vec3d::Zero());
    scene.Animate(someone, scene.Rig);
    scene.RunTicks(2);
    EXPECT_EQ(scene.Simulation().BodyCount(), 1u);
    const RaycastHit hit = scene.ShotAt(kHead);
    EXPECT_EQ(hit.Entity, someone);
    EXPECT_EQ(hit.Region, scene.Tag("test.region.head"));

    // One that gets a capsule later is still struck on its parts alone.
    scene.AfterEachPhase = [&] { scene.ExpectOneAnswer(); };
    scene.Entities.AddComponent(someone, CharacterController{ .Radius = 0.4f, .Height = 1.8f });
    scene.RunTicks(2);
    EXPECT_EQ(scene.Simulation().BodyCount(), kBodiesOfOne);
}

TEST(PosedHitBody, ARigOnAChildNamesTheCharacterItIsUnder)
{
    Fixture scene;
    const EntityId someone = scene.Place(Vec3d::Zero());
    scene.Entities.AddComponent(someone, CharacterController{ .Radius = 0.4f, .Height = 1.8f });
    const EntityId body = scene.Place(Vec3d::Zero());
    scene.Entities.AddComponent(body, Parent{ someone });
    scene.Animate(body, scene.Rig);
    scene.RunTicks(3);
    EXPECT_EQ(scene.ShotAt(kHead).Entity, someone);
    scene.ExpectOneAnswer();
    EXPECT_FALSE(scene.CapsuleIsStruck(Vec3d::Zero()));
}

TEST(PosedHitBody, WhoShotsPassIsPassedByShotsInEveryPart)
{
    Fixture scene;
    CollisionProfiles& profiles = scene.Entities.AddResource<CollisionProfiles>();
    std::string refusal;
    ASSERT_TRUE(profiles.AddProfile("Unseen", std::array<std::string, 1>{ "Character" },
                                    std::array<std::string, 1>{ "World" }, refusal)) << refusal;
    const EntityId someone = scene.Figure();
    const auto take = [&](CollisionProfileId profile) {
        scene.Entities.TryGet<CharacterController>(someone)->Profile = profile;
        scene.RunTicks(3);
    };
    take(profiles.Find("Unseen"));
    EXPECT_EQ(scene.Simulation().BodyCount(), kBodiesOfOne);
    EXPECT_FALSE(scene.ShotAlongZ(kChest).Hit);

    take({});
    scene.ExpectOneAnswer();
    EXPECT_TRUE(scene.PartsAreStruck(Vec3d::Zero())) << "changed while the parts are there";
    take(profiles.Find("Unseen"));
    EXPECT_FALSE(scene.ShotAlongZ(kChest).Hit) << "and changed back";

    scene.Entities.AddComponent(someone, CharacterMoverSuspended{});
    scene.RunTicks(2);
    EXPECT_FALSE(scene.CapsuleOf(someone).IsValid());
    EXPECT_FALSE(scene.ShotAlongZ(kChest).Hit) << "and in a seat";
}

TEST(PosedHitBody, AScaledCharacterHasScaledParts)
{
    Fixture scene;
    const EntityId someone = scene.Place(Vec3d::Zero(), PersistentStoragePartition, 2.0f);
    scene.Animate(someone, scene.Rig);
    scene.RunTicks(2);
    const RaycastHit hit = scene.ShotAt(kHead * 2.0f);
    ASSERT_TRUE(hit.Hit);
    EXPECT_NEAR(hit.Point.X, 0.24f, 0.01f);
}

TEST(PosedHitBody, AShapeIsInMetresWhateverScaleItsSkeletonWasExportedWith)
{
    constexpr float exported = 0.25f;
    SkeletonData skeleton = FigureSkeleton();
    skeleton.Joints[0].BindScale = Vec3d(exported, exported, exported);
    for (SkeletonJoint& joint : skeleton.Joints)
        joint.BindTranslation = joint.BindTranslation * (1.0f / exported);
    Fixture scene(false, 0, kAnatomy, skeleton);
    const EntityId someone = scene.Place(Vec3d::Zero());
    scene.Animate(someone, scene.Rig);
    scene.RunTicks(2);
    // The clip puts the chest in the root's units, which are a quarter as long.
    const RaycastHit hit = scene.ShotAt(kChest * exported + (kHead - kChest));
    EXPECT_EQ(hit.Region, scene.Tag("test.region.head"));
    EXPECT_NEAR(hit.Point.X, 0.12f, 0.01f);
}

TEST(PosedHitBody, WhoIsSetAsideByASeatIsStruckOnTheirPartsWhereTheyAre)
{
    Fixture scene;
    const EntityId someone = scene.Figure();
    scene.RunTicks(2);
    scene.Entities.AddComponent(someone, CharacterMoverSuspended{});
    const Vec3d seat(4.0f, 0.0f, 0.0f);
    scene.Entities.TryGet<LocalTransform>(someone)->Value.Position = seat;
    scene.RunTicks(2);
    EXPECT_TRUE(scene.PartsAreStruck(seat));
    EXPECT_FALSE(scene.ShotAlongZ(kChest).Hit);
    EXPECT_FALSE(scene.CapsuleIsStruck(seat));
}

TEST(PosedHitBody, ARelocatedCharacterIsStruckWhereItNowIsBeforeTheNextTick)
{
    Fixture scene;
    const EntityId someone = scene.Figure();
    scene.RunTicks(3);
    const Vec3d there(20.0f, 0.0f, 0.0f);
    ASSERT_EQ(RelocateEntity(scene.Entities, someone, { .Mapping = { there, Quatf::Identity(), Vec3d::One() } }).Outcome,
              RelocationOutcome::Relocated);
    EXPECT_FALSE(scene.ShotAlongZ(kChest).Hit);
    EXPECT_TRUE(scene.PartsAreStruck(there));
}

TEST(PosedHitBody, WithNoRoomForThePartsTheCapsuleIsStruckAndItIsCounted)
{
    Fixture scene;
    (void)scene.Figure();
    // The capsule takes the last place there is.
    std::vector<PhysicsBodyId> filling = FillTheWorld(scene.Simulation());
    FreeOne(scene.Simulation(), filling);
    scene.RunTicks(1);
    scene.AfterEachPhase = [&] { scene.ExpectOneAnswer(); };
    scene.RunTicks(3);
    EXPECT_EQ(scene.Parts->Refused(), 1u);
    EXPECT_TRUE(scene.CapsuleIsStruck(Vec3d::Zero()));

    FreeOne(scene.Simulation(), filling);
    scene.RunTicks(1);
    EXPECT_EQ(scene.Parts->Refused(), 0u);
    EXPECT_TRUE(scene.PartsAreStruck(Vec3d::Zero()));
}

TEST(PosedHitBody, OnceOneIsRefusedNobodyElsesPartsAreMadeThatTick)
{
    Fixture scene;
    const EntityId crowd[] = { scene.Figure(), scene.Figure(Vec3d(4.0f, 0.0f, 0.0f)), scene.Figure(Vec3d(8.0f, 0.0f, 0.0f)) };
    for (const EntityId someone : crowd)
        scene.Entities.TryGet<AnimRig>(someone)->Rig = {};
    scene.RunTicks(1);
    std::vector<PhysicsBodyId> filling = FillTheWorld(scene.Simulation());
    for (const EntityId someone : crowd)
        scene.Entities.TryGet<AnimRig>(someone)->Rig = scene.Rig;

    const auto refusedByAWorldThatIsFull = [&] {
        const std::uint64_t before = scene.Simulation().GetCapacityFailures().BodiesRefused;
        scene.RunTicks(1);
        return scene.Simulation().GetCapacityFailures().BodiesRefused - before;
    };
    EXPECT_EQ(refusedByAWorldThatIsFull(), 1u);
    EXPECT_EQ(scene.Parts->Refused(), 3u) << "everyone without parts is counted";
    FreeOne(scene.Simulation(), filling);
    EXPECT_EQ(refusedByAWorldThatIsFull(), 1u);
    EXPECT_EQ(scene.Parts->Refused(), 2u) << "and it is tried again on the next tick";
}

TEST(PosedHitBody, ABoneNobodyHasIsSaidOnceAndTheOtherPartsAreStruck)
{
    std::string anatomy(kAnatomy);
    anatomy.replace(anatomy.find(R"("bone": "head")"), 14, R"("bone": "skull")");
    anatomy.replace(anatomy.find(R"("bone": "leg_r")"), 15, R"("bone": "twin")");
    Fixture scene(false, 0, anatomy);
    std::vector<std::string> lines;
    scene.Logging.AddSink<AnatomyLines>(lines);
    (void)scene.Figure();
    (void)scene.Figure(Vec3d(10.0f, 0.0f, 0.0f));
    scene.RunTicks(5);
    ASSERT_EQ(lines.size(), 2u);
    for (const char* named : { "figure.anatomy.sdata", "{head}", "'skull'" })
        EXPECT_NE(lines[0].find(named), std::string::npos) << lines[0];
    for (const char* named : { "figure.anatomy.sdata", "{leg_r}", "more than one joint named 'twin'" })
        EXPECT_NE(lines[1].find(named), std::string::npos) << lines[1];
    EXPECT_TRUE(scene.PartsAreStruck(Vec3d::Zero()));
    EXPECT_TRUE(scene.ShotAlongZ(kLeftLeg).Hit);
    EXPECT_FALSE(scene.ShotAt(kHead).Hit);
}

TEST(PosedHitBody, AnAnatomyForAnotherSkeletonIsSaidAndLeavesTheCapsuleStruck)
{
    std::string anatomy(kAnatomy);
    anatomy.replace(anatomy.find(kSkeleton), kSkeleton.size(), "asset://other/other.sskel");
    Fixture scene(false, 0, anatomy);
    // Whose bones have the same names.
    (void)scene.Skeletons.Register("asset://other/other.sskel", FigureSkeleton());
    std::vector<std::string> lines;
    scene.Logging.AddSink<AnatomyLines>(lines);
    (void)scene.Figure();
    scene.RunTicks(5);
    scene.ExpectOneAnswer();
    EXPECT_TRUE(scene.CapsuleIsStruck(Vec3d::Zero()));
    ASSERT_EQ(lines.size(), 1u);
    for (const char* named : { "anatomy.other_skeleton", "figure.anatomy.sdata", "$.data.skeleton",
                               "asset://other/other.sskel", "asset://figure/figure.sskel" })
        EXPECT_NE(lines[0].find(named), std::string::npos) << lines[0];
}

TEST(PosedHitBody, ACapsuleGivesWayUntilTheLastOfTwoRigsUnderItHasGone)
{
    const auto dies = [](Fixture& scene, EntityId rigged) { scene.Entities.DestroyEntity(rigged); };
    const auto losesItsRig = [](Fixture& scene, EntityId rigged) { scene.Entities.RemoveComponent<AnimRig>(rigged); };
    constexpr int phases = 3;
    for (int which = 0; which < 2 * 2 * phases; ++which)
    {
        SCOPED_TRACE(which);
        Fixture scene;
        const EntityId someone = scene.Place(Vec3d::Zero());
        scene.Entities.AddComponent(someone, CharacterController{ .Radius = 0.4f, .Height = 1.8f });
        std::vector<EntityId> rigged;
        for (int i = 0; i < 2; ++i)
        {
            rigged.push_back(scene.Place(Vec3d::Zero()));
            scene.Entities.AddComponent(rigged.back(), Parent{ someone });
            scene.Animate(rigged.back(), scene.Rig);
        }
        scene.RunTicks(2);
        ASSERT_EQ(scene.StruckBodies().size(), 2u) << "several anatomies under a character add up";
        std::swap(rigged[0], rigged[static_cast<std::size_t>(which % 2)]);

        int phase = 0;
        std::size_t going = 0;
        scene.AfterEachPhase = [&] {
            // One goes in the first tick and the other two ticks later, each after the same phase.
            if (going < 2 && phase++ == which / 4 + static_cast<int>(going) * 2 * phases)
                which % 4 < 2 ? dies(scene, rigged[going++]) : losesItsRig(scene, rigged[going++]);
            const std::set<std::uint32_t> struck = scene.StruckBodies();
            const std::uint32_t parts = scene.Simulation().BodyCount() - 1u;
            const bool capsule = struck.contains(scene.CapsuleOf(someone).Value);
            EXPECT_EQ(capsule, parts == 0) << "after phase " << phase;
            EXPECT_EQ(struck.size(), std::max(parts, 1u)) << "after phase " << phase;
        };
        scene.RunTicks(2);
        EXPECT_EQ(scene.Simulation().BodyCount(), kBodiesOfOne);
        scene.RunTicks(3);
        EXPECT_EQ(scene.Simulation().BodyCount(), 1u);
        EXPECT_TRUE(scene.CapsuleIsStruck(Vec3d::Zero()));
    }
}

TEST(PosedHitBody, WhatHangsFromACharacterAndIsOneItselfLeavesThatCharacterItsCapsule)
{
    Fixture scene;
    const EntityId someone = scene.Place(Vec3d::Zero());
    scene.Entities.AddComponent(someone, CharacterController{ .Radius = 0.4f, .Height = 1.8f });
    const Vec3d aside(4.0f, 0.0f, 0.0f);
    const EntityId passenger = scene.Figure(aside);
    scene.RunTicks(2);
    // Now, because making a character's mover takes it out from under whatever it was placed beneath.
    scene.Entities.AddComponent(passenger, Parent{ someone });
    scene.AfterEachPhase = [&] { scene.ExpectOneAnswer(); };
    scene.RunTicks(3);
    ASSERT_TRUE(scene.Entities.HasComponent<Parent>(passenger));
    EXPECT_TRUE(scene.CapsuleIsStruck(Vec3d::Zero()));
    EXPECT_EQ(scene.ShotAlongZ(aside + kChest).Entity, passenger);
    EXPECT_TRUE(scene.PartsAreStruck(aside));
}
