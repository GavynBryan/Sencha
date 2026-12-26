// Named collision filters: the engine's, those a project declares as content, and a
// collider or character that names one.

#include <assets/runtime/ContentVocabulary.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetRegistry.h>
#include <core/json/JsonParser.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <physics/CharacterMoverPool.h>
#include <physics/CollisionProfileDeclarations.h>
#include <physics/CollisionProfiles.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsRegistration.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/transform/TransformComponents.h>
#include "../support/LooseContent.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <format>
#include <fstream>

namespace
{
using Names = std::vector<std::string>;

struct Content
{
    std::filesystem::path Root = std::filesystem::temp_directory_path() / "sencha_collision_profiles"
                               / ::testing::UnitTest::GetInstance()->current_test_info()->name();
    LoggingProvider Logging;
    ComponentSerializerRegistry Serializers;
    RuntimeAssets Assets{ Logging, Serializers };

    Content()
    {
        std::filesystem::remove_all(Root);
        std::filesystem::create_directories(Root);
    }
    ~Content() { std::filesystem::remove_all(Root); }

    void Write(const std::string& name, std::string_view data)
    {
        std::ofstream(Root / name) << R"({ "type": "physics.collision_profiles", "version": 1, "data": )" << data
                                   << " }";
    }

    Names DeclareInto(World& world)
    {
        (void)ScanAssetsDirectory(Root.generic_string(), Assets.Registry, Assets.Assets.Kinds());
        Names errors;
        DeclareContentVocabulary(Assets, world, ContentVocabularyReload::Once, errors);
        return errors;
    }
};

EntityId Place(World& world, const Vec3d& position)
{
    Transform3f transform;
    transform.Position = position;
    const EntityId entity = world.CreateEntity(StoragePartitionId::Default());
    world.AddComponent<LocalTransform>(entity, LocalTransform{ transform });
    return entity;
}

void RegisterForBodies(World& world)
{
    world.RegisterComponent<LocalTransform>();
    RegisterPhysicsComponents(world);
}

StoragePartitionSet DefaultPartition()
{
    StoragePartitionSet partitions;
    partitions.Add(StoragePartitionId::Default());
    return partitions;
}
} // namespace

TEST(CollisionProfiles, AWorldWithoutAnyDeclaredHasTheEnginesOwn)
{
    const World world;
    const CollisionProfiles& profiles = CollisionProfilesOf(world);
    ASSERT_EQ(profiles.Profiles().size(), 6u);
    EXPECT_EQ(profiles.Find(profiles.Find("World"))->Filter, kWorldCollision);
    EXPECT_EQ(profiles.Find(profiles.Find("Prop"))->Filter, kPropCollision);
    EXPECT_EQ(profiles.Find(profiles.Find("Character"))->Filter, kCharacterCollision);
    EXPECT_EQ(profiles.Find(profiles.Find("Shot"))->Filter, kShotQuery);
    EXPECT_EQ(profiles.Find(profiles.Find("Sight"))->Filter, kSightQuery);
    EXPECT_EQ(profiles.Find(profiles.Find("Debris"))->Filter, kDebrisCollision);
    EXPECT_FALSE(profiles.Find("").IsValid());
    EXPECT_FALSE(profiles.Find("Glass").IsValid());
    EXPECT_EQ(profiles.FilterOr({}, kPropCollision), kPropCollision);
}

TEST(CollisionProfiles, AGameHasTwentyFourChannelsAndTheNextIsRefused)
{
    CollisionProfiles profiles;
    std::string refusal;
    for (int i = 0; i < 24; ++i)
        ASSERT_TRUE(profiles.AddChannel(std::format("Channel {}", i), refusal)) << refusal;
    EXPECT_TRUE(profiles.AddChannel("Channel 0", refusal)) << "one already held takes no bit";
    EXPECT_FALSE(profiles.AddChannel("One more", refusal));
    EXPECT_NE(refusal.find("One more"), std::string::npos) << refusal;

    ASSERT_TRUE(profiles.AddProfile("Edges", Names{ "Channel 0", "Channel 23" }, Names{ "Sight" }, refusal));
    EXPECT_EQ(profiles.Find(profiles.Find("Edges"))->Filter,
              (CollisionFilter{ .Is = (1u << 8) | (1u << 31), .Meets = CollisionChannels::Sight }));
}

TEST(CollisionProfiles, ATakenNameOrAnUnknownChannelIsRefusedAndTheFirstStands)
{
    CollisionProfiles profiles;
    std::string refusal;
    EXPECT_FALSE(profiles.AddProfile("Prop", Names{ "Prop" }, Names{}, refusal));
    EXPECT_EQ(profiles.Find(profiles.Find("Prop"))->Filter, kPropCollision);
    EXPECT_FALSE(profiles.AddProfile("Pane", Names{ "Glass" }, Names{ "World" }, refusal));
    EXPECT_NE(refusal.find("'Glass'"), std::string::npos) << refusal;
    EXPECT_FALSE(profiles.Find("Pane").IsValid());
    EXPECT_FALSE(profiles.AddProfile("Pane", Names{ "" }, Names{ "World" }, refusal)) << "a reserved bit has no name";
}

TEST(CollisionProfiles, ContentDeclaresThemAcrossFilesInPathOrder)
{
    Content content;
    content.Write("a.sdata", R"({ "channels": [], "profiles": [
        { "name": "Pane", "is": [ "Glass" ], "meets": [ "Prop", "Character" ] } ] })");
    content.Write("b.sdata", R"({ "channels": [ "Glass" ], "profiles": [
        { "name": "Player Clip", "is": [ "World" ], "meets": [ "Character" ] } ] })");
    World world;
    const Names errors = content.DeclareInto(world);
    ASSERT_TRUE(errors.empty()) << errors.front();

    const CollisionProfiles& profiles = CollisionProfilesOf(world);
    ASSERT_EQ(profiles.Profiles().size(), 8u);
    EXPECT_EQ(profiles.Profiles()[6].Name, "Pane");
    EXPECT_EQ(profiles.Profiles()[6].Filter,
              (CollisionFilter{ .Is = 1u << kFirstGameCollisionChannel,
                                .Meets = CollisionChannels::Prop | CollisionChannels::Character }));
    EXPECT_EQ(profiles.Profiles()[7].Name, "Player Clip");
    EXPECT_TRUE(content.DeclareInto(world).empty()) << "declaring the same again is fine";
}

TEST(CollisionProfiles, ADeclarationThatDoesNotHoldIsReported)
{
    Content content;
    content.Write("bad.sdata", R"({ "profiles": [ { "name": "Half", "is": [ "World" ] } ] })");
    content.Write("stray.sdata", R"({ "profiles": [ { "name": "Pane", "is": [ "Glass" ], "meets": [] } ] })");
    World world;
    const Names errors = content.DeclareInto(world);
    ASSERT_EQ(errors.size(), 2u);
    EXPECT_NE(errors[0].find("bad.sdata"), std::string::npos) << errors[0];
    EXPECT_NE(errors[1].find("'Glass'"), std::string::npos) << errors[1];
}

TEST(CollisionProfiles, AColliderNamingOneHasItAndOneNamingNoneIsDerived)
{
    World world;
    RegisterForBodies(world);
    std::string refusal;
    ASSERT_TRUE(world.AddResource<CollisionProfiles>().AddProfile("Clip", Names{ "World" }, Names{ "Character" },
                                                                  refusal));
    const EntityId clip = Place(world, Vec3d::Zero());
    world.AddComponent<Collider>(clip, Collider{ .Profile = CollisionProfilesOf(world).Find("Clip") });
    const EntityId wall = Place(world, Vec3d(10.0f, 0.0f, 0.0f));
    world.AddComponent<Collider>(wall, Collider{});
    const EntityId crate = Place(world, Vec3d(20.0f, 0.0f, 0.0f));
    world.AddComponent<Collider>(crate, Collider{});
    world.AddComponent<RigidBody>(crate, RigidBody{ .Motion = BodyMotion::Dynamic });

    PhysicsWorld physics;
    RigidBodyBinding binding(physics);
    binding.SyncToPhysics(world, DefaultPartition(), 1.0f / 60.0f);
    const auto filter = [&](EntityId entity) {
        return physics.GetCollisionFilter(world.TryGet<PhysicsBodyLink>(entity)->Body);
    };
    EXPECT_EQ(filter(clip),
              (CollisionFilter{ .Is = CollisionChannels::World, .Meets = CollisionChannels::Character }));
    EXPECT_EQ(filter(wall), kWorldCollision);
    EXPECT_EQ(filter(crate), kPropCollision);
}

TEST(CollisionProfiles, ACharacterNamingOneIsStruckByWhatItMeets)
{
    World world;
    RegisterForBodies(world);
    std::string refusal;
    ASSERT_TRUE(world.AddResource<CollisionProfiles>().AddProfile("Unseen", Names{ "Character" },
                                                                  Names{ "World", "Prop", "Shot" }, refusal));
    const EntityId unseen = Place(world, Vec3d(5.0f, 0.0f, 0.0f));
    world.AddComponent<CharacterController>(
        unseen, CharacterController{ .Profile = CollisionProfilesOf(world).Find("Unseen") });
    const EntityId plain = Place(world, Vec3d(10.0f, 0.0f, 0.0f));
    world.AddComponent<CharacterController>(plain, CharacterController{});

    PhysicsWorld physics;
    CharacterMoverPool pool(physics);
    pool.Reconcile(world, DefaultPartition());
    const auto struck = [&](CollisionFilter query) {
        return PhysicsQueries(physics)
            .Raycast(Vec3d::Zero(), Vec3d(1.0f, 0.0f, 0.0f), 50.0f, PhysicsQueryFilter{ .Collision = query })
            .Entity;
    };
    EXPECT_EQ(struck(kShotQuery), unseen);
    EXPECT_EQ(struck(kSightQuery), plain);
}
