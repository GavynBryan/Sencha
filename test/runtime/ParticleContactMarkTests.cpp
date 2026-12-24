// The marks colliding particles leave: which contacts leave one, how many a frame, on what they land, and that they
// never cost any other mark its place (docs/particles/runtime.md, "Contact marks").

#include "DecalMarkScene.h"
#include "ParticleTestContent.h"

#include <app/GameContexts.h>
#include <assets/data/DataType.h>
#include <assets/material/MaterialLoader.h>
#include <camera/PresentedFrame.h>
#include <core/config/EngineConfig.h>
#include <jobs/JobSystem.h>
#include <particles/ParticleSystem.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>
#include <runtime/RuntimeFrameLoop.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <format>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
struct ContactPhysics
{
    PhysicsWorld World{ PhysicsWorldConfig{ .MaxBodies = 64, .MaxBodyPairs = 64, .MaxContactConstraints = 64 } };
    PhysicsQueries Queries{ World };

    void AddBox(const Vec3d& centre, const Vec3d& size, EntityId entity = {})
    {
        BodyDesc box;
        box.Shape = CollisionShape::MakeBox(size * 0.5f);
        box.Position = centre;
        box.Layer = CollisionLayer::Static;
        box.UserData = PackEntity(entity);
        (void)World.AddBody(box);
    }

    // Its front is the plane z = 0, as that of DecalMarkScene::PlaceWall.
    void AddWall(EntityId entity = {}) { AddBox(Vec3d(0.0f, 0.0f, -0.1f), Vec3d(10.0f, 10.0f, 0.2f), entity); }
};

// `count` particles that stop where they strike.
std::string Stopping(int count, std::string_view atContact)
{
    return std::format(R"({{ "emitters": [ {{ "max_particles": 256, "bursts": [ {{ "count": {} }} ], "lifetime": [10, 10],
        "shape": "cone", "angle": 20, "speed": [10, 10], "collides": true, "on_contact": "stop", {} }} ] }})",
                       count, atContact);
}
constexpr std::string_view kLeavesBurn = R"("contact_mark": "asset://marks/burn.sdata")";

// A wall that takes marks and stops particles, in a World whose particle system leaves them on it.
struct SprayedWall
{
    explicit SprayedWall(Logger* log = nullptr)
        : Wall(Scene.PlaceWall())
        , Particles(Scene.Entities.AddResource<ParticleRuntime>())
        , System(Content.Effects, log, nullptr,
                 { .Physics = &Physics.World, .Marks = &Scene.Marks, .Materials = &Scene.Materials })
    {
        Physics.AddWall(Wall);
        AddMark("asset://marks/burn.sdata", "asset://hole.smat");
        Partitions.Add(StoragePartitionId::Default());
        System.Settings.MaxStepSeconds = 1.0f;
    }

    void AddMark(std::string path, std::string material)
    {
        DecalMarkDefinition mark;
        mark.Material = std::move(material);
        (void)Content.Effects.Register(std::move(path), std::string(kDecalMarkType),
                                       std::make_shared<const DecalMarkDefinition>(mark));
    }

    // Emits toward the wall from half a metre in front of `at`.
    void Spray(DataAssetHandle effect, const Vec3d& at, std::uint64_t seed = 1)
    {
        ASSERT_TRUE(Particles.Enqueue(
            { .Effect = effect, .Point = at + Vec3d(0.0f, 0.0f, 0.5f), .Normal = Vec3d(0.0f, 0.0f, -1.0f), .Seed = seed }));
    }

    void StepParticles(double seconds)
    {
        Seconds += seconds;
        PresentationUpdateContext ctx{ .Config = Config,
                                       .Runtime = Loop,
                                       .Presentation = { .SimulationSeconds = Seconds },
                                       .Frame = Presented,
                                       .Entities = Scene.Entities,
                                       .Partitions = Partitions };
        System.PresentationUpdate(ctx);
    }

    ParticleTestContent Content; // outlives the Scene, whose particles hold its effects
    DecalMarkScene Scene;
    EntityId Wall;
    ContactPhysics Physics;
    ParticleRuntime& Particles;
    ParticleSystem System;
    EngineConfig Config;
    RuntimeFrameLoop Loop;
    PresentedFrame Presented;
    StoragePartitionSet Partitions;
    double Seconds = 0.0;
};

struct ContactCounts
{
    std::uint32_t Effects = 0, EffectsRefused = 0, Marks = 0, MarksRefused = 0;
    bool operator==(const ContactCounts&) const = default;
};

// Five particles strike a wall in one update, each playing an effect and leaving a mark.
ContactCounts FiveContactsUnder(std::uint32_t mostEffects, std::uint32_t mostMarks)
{
    ContactPhysics physics;
    physics.AddWall();
    ParticleTestContent content;
    (void)content.Add("asset://puff.sdata", R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1] } ] })");
    const DataAssetHandle spray = content.Add(
        "asset://spray.sdata", Stopping(5, std::format(R"("contact_effect": "asset://puff.sdata", {})", kLeavesBurn)));
    content.Runtime.Settings.MaxContactEffects = mostEffects;
    content.Runtime.Settings.MaxContactMarks = mostMarks;
    (void)content.Emit(spray, Vec3d(0.0f, 0.0f, 0.5f), 1, Vec3d(0.0f, 0.0f, -1.0f));
    content.Runtime.Update(content.Effects, 0.5, { .Collision = &physics.Queries });
    const ParticleUpdateStats& update = content.Runtime.LastUpdate();
    EXPECT_EQ(content.Runtime.ContactMarks().size(), update.ContactMarks);
    return { update.ContactEffects, update.RefusedContactEffects, update.ContactMarks, update.RefusedContactMarks };
}
} // namespace

TEST(ParticleContactMarks, AContactLeavesOneWhereItStruck)
{
    SprayedWall sprayed;
    sprayed.Spray(sprayed.Content.Add("asset://spray.sdata", Stopping(1, kLeavesBurn)), Vec3d(1.0f, 2.0f, 0.0f));
    sprayed.StepParticles(0.0);
    EXPECT_TRUE(sprayed.Particles.ContactMarks().empty());
    sprayed.StepParticles(0.5);
    ASSERT_EQ(sprayed.Particles.ContactMarks().size(), 1u);
    const DecalMarkPlace place = sprayed.Particles.ContactMarks()[0].Place;
    EXPECT_NEAR(place.Point.Z, kParticleContactSeparation, 1.0e-4f);
    EXPECT_NEAR(place.Normal.Z, 1.0f, 1.0e-4f);
    EXPECT_EQ(place.Target, sprayed.Wall);

    sprayed.Scene.Frame();
    ASSERT_EQ(sprayed.Scene.Marks.On(sprayed.Wall).size(), 1u);
    const Vec3d centre = sprayed.Scene.Marks.On(sprayed.Wall)[0].Bounds.Center();
    EXPECT_NEAR(centre.X, place.Point.X, 0.01f);
    EXPECT_NEAR(centre.Y, place.Point.Y, 0.01f);

    sprayed.StepParticles(0.1);
    EXPECT_TRUE(sprayed.Particles.ContactMarks().empty()) << "what has come to rest strikes nothing more";
}

TEST(ParticleContactMarks, OneThatStrikesACrateMarksTheCrateAndNotTheWallBehind)
{
    SprayedWall sprayed;
    const Vec3d size(1.0f, 1.0f, 0.04f);
    const Vec3d at(0.0f, 0.0f, 0.02f);
    const EntityId crate = sprayed.Scene.Place(sprayed.Scene.AddMesh(DecalMarkScene::Slab(size)), at);
    sprayed.Scene.MakeMovable(crate);
    sprayed.Physics.AddBox(at, size, crate);
    sprayed.Spray(sprayed.Content.Add("asset://spray.sdata", Stopping(1, kLeavesBurn)), Vec3d::Zero());
    sprayed.StepParticles(0.0);
    sprayed.StepParticles(0.5);
    sprayed.Scene.Frame();
    EXPECT_EQ(sprayed.Scene.Marks.On(crate).size(), 1u);
    EXPECT_TRUE(sprayed.Scene.Marks.On(sprayed.Wall).empty());
}

TEST(ParticleContactMarks, MarksAndEffectsEachStopAtTheirOwnLimit)
{
    EXPECT_EQ(FiveContactsUnder(5, 5), (ContactCounts{ .Effects = 5, .Marks = 5 })) << "at both limits";
    EXPECT_EQ(FiveContactsUnder(5, 4), (ContactCounts{ .Effects = 5, .Marks = 4, .MarksRefused = 1 }));
    EXPECT_EQ(FiveContactsUnder(4, 5), (ContactCounts{ .Effects = 4, .EffectsRefused = 1, .Marks = 5 }));
    EXPECT_EQ(FiveContactsUnder(0, 5), (ContactCounts{ .EffectsRefused = 5, .Marks = 5 }));
    EXPECT_EQ(FiveContactsUnder(5, 0), (ContactCounts{ .Effects = 5, .MarksRefused = 5 }));
}

TEST(ParticleContactMarks, TheParticlesChosenToPlayTheEffectAreThoseThatLeaveAMark)
{
    ContactPhysics physics;
    physics.AddWall();
    ParticleTestContent content;
    (void)content.Add("asset://puff.sdata", R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1] } ] })");
    const DataAssetHandle spray = content.Add(
        "asset://spray.sdata",
        Stopping(100, std::format(R"("contact_effect": "asset://puff.sdata", "contact_chance": 0.25, {})", kLeavesBurn)));
    content.Runtime.Settings.MaxContactEffects = 100;
    content.Runtime.Settings.MaxContactMarks = 100;
    (void)content.Emit(spray, Vec3d(0.0f, 0.0f, 0.5f), 1, Vec3d(0.0f, 0.0f, -1.0f));
    content.Runtime.Update(content.Effects, 0.5, { .Collision = &physics.Queries });
    std::vector<Vec3d> marked;
    for (const ParticleContactMark& mark : content.Runtime.ContactMarks())
        marked.push_back(mark.Place.Point);
    EXPECT_GT(marked.size(), 10u);
    EXPECT_LT(marked.size(), 40u);
    content.Runtime.Update(content.Effects, 0.0, { .Collision = &physics.Queries });
    std::vector<Vec3d> played;
    for (const ParticleEffectHandle puff : content.Runtime.Started())
        played.push_back(content.Runtime.Find(puff)->Frame.Origin);
    EXPECT_EQ(played, marked);
}

TEST(ParticleContactMarks, ABurstOfThemCostsAWeaponNoneOfItsHoles)
{
    SprayedWall sprayed;
    DecalMarkScene& scene = sprayed.Scene;
    sprayed.System.Settings.MaxContactMarks = 256;
    scene.Marks.MaxPieces = 300;
    const DataAssetHandle spray = sprayed.Content.Add("asset://spray.sdata", Stopping(200, kLeavesBurn));

    // For thirty frames a weapon fires while two hundred sparks a frame strike the wall all round it.
    std::uint32_t sparksRefused = 0;
    for (std::size_t shot = 0; shot < 30; ++shot)
    {
        sprayed.Spray(spray, DecalMarkScene::Apart(shot), shot + 1);
        sprayed.StepParticles(0.05);
        ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(DecalMarkScene::Apart(shot), {}, 0.2f))) << "shot " << shot;
        scene.Frame();
        sparksRefused += scene.Marks.LastUpdate().RefusedWaiting;
        const auto holes = std::ranges::count_if(scene.Drawn(), [](const DecalMarkDraw& draw) {
            return draw.Bounds.Size().X > 0.15f || draw.Bounds.Size().Y > 0.15f;
        });
        ASSERT_EQ(static_cast<std::size_t>(holes), shot + 1) << "each hole lands in the frame of its shot, and all stay";
    }
    EXPECT_GT(sparksRefused, 0u) << "more sparks struck than could wait";
    EXPECT_EQ(scene.Marks.LivingPieces(), 300u) << "sparks fill the room the holes leave";
}

namespace
{
// Resident under its asset path, its material a decal's and its textures there.
DataAssetHandle AddMarkOfTheFpsTemplate(DataAssetCache& definitions, std::string_view file)
{
    const std::filesystem::path assets = "templates/fps/assets";
    DecalMarkDefinition mark;
    std::string error;
    EXPECT_TRUE(ReadDataType(ParticleTestContent::ShippedData(assets / file), mark, error)) << file << ": " << error;

    const auto fileOf = [&](std::string_view asset) {
        constexpr std::string_view scheme = "asset://";
        EXPECT_TRUE(asset.starts_with(scheme)) << file << " names '" << asset << "'";
        return std::filesystem::path(SENCHA_REPO_ROOT) / assets / asset.substr(std::min(scheme.size(), asset.size()));
    };
    MaterialDescription material;
    MaterialParseError problem;
    EXPECT_TRUE(LoadMaterialFromFile(fileOf(mark.Material).string(), material, &problem)) << problem.Message;
    EXPECT_EQ(material.AlphaMode, MaterialAlphaMode::Decal) << mark.Material;
    for (const AssetRef& texture : { material.BaseColorTexture, material.NormalTexture })
        EXPECT_TRUE(std::filesystem::is_regular_file(fileOf(texture.Path))) << mark.Material << " wears " << texture.Path;

    return definitions.Register(std::format("asset://{}", file), std::string(kDecalMarkType),
                                std::make_shared<const DecalMarkDefinition>(mark));
}
} // namespace

TEST(ParticleContactMarks, TheFpsTemplatesSparksAndBloodLeaveTheirs)
{
    struct Shipped
    {
        std::string_view Effect, Mark;
    };
    for (const Shipped& shipped : { Shipped{ "bolt_impact", "marks/scorch.sdata" },
                                    Shipped{ "blood_spray", "marks/blood.sdata" } })
    {
        SprayedWall sprayed;
        const DataAssetHandle shippedMark = AddMarkOfTheFpsTemplate(sprayed.Content.Effects, shipped.Mark);
        // Played off a floor, onto which its particles fall back.
        sprayed.Physics.AddBox(Vec3d(50.0f, -0.1f, 0.0f), Vec3d(10.0f, 0.2f, 10.0f));
        const DataAssetHandle effect = sprayed.Content.AddEffectOf("templates/fps/assets", shipped.Effect);
        ASSERT_TRUE(sprayed.Particles.Enqueue(
            { .Effect = effect, .Point = Vec3d(50.0f, 0.0f, 0.0f), .Normal = Vec3d::Up(), .Seed = 1 }));
        std::size_t left = 0;
        for (int frame = 0; frame < 120; ++frame)
        {
            sprayed.StepParticles(1.0 / 60.0);
            for (const ParticleContactMark& mark : sprayed.Particles.ContactMarks())
            {
                EXPECT_EQ(mark.Mark, shippedMark);
                ++left;
            }
        }
        EXPECT_GE(left, 1u) << shipped.Effect;
    }
}

TEST(ParticleContactMarks, OneThatCannotBeLeftIsReportedOnce)
{
    LoggingProvider logging;
    CapturedLog& log = logging.AddSink<CapturedLog>();
    SprayedWall sprayed(&logging.GetLogger<ParticleSystem>());
    (void)sprayed.Scene.Materials.Register("asset://brick.smat", Material{});
    sprayed.AddMark("asset://marks/brick.sdata", "asset://brick.smat");
    sprayed.Spray(sprayed.Content.Add("asset://spray.sdata",
                                      Stopping(5, R"("contact_mark": "asset://marks/brick.sdata")")),
                  Vec3d::Zero());
    for (int frame = 0; frame < 4; ++frame)
        sprayed.StepParticles(0.02);
    sprayed.Scene.Frame();
    EXPECT_EQ(sprayed.Scene.Marks.LivingMarks(), 0u);
    EXPECT_EQ(log.Count(LogLevel::Warning, "asset://marks/brick.sdata"), 1u);
}

namespace
{
// Enough wander to be moved across workers, beside two emitters that collide and leave marks.
std::vector<ParticleContactMark> MarksLeftWith(JobSystem* jobs, std::uint32_t mostMarks)
{
    ContactPhysics physics;
    physics.AddWall();
    ParticleTestContent content({ .Particles = 65536, .BlockSize = 32, .Effects = 16, .SpawnRequests = 16 });
    content.Runtime.Settings.MaxContactMarks = mostMarks;
    const std::string wandering = R"({ "max_particles": 12000, "bursts": [ { "count": 12000 } ], "lifetime": [5, 5],
        "speed": [1, 3], "turbulence": 0.5 })";
    const std::string striking = std::format(R"({{ "max_particles": 200, "bursts": [ {{ "count": 200 }} ], "lifetime": [5, 5],
        "shape": "cone", "angle": 60, "speed": [2, 9], "turbulence": 0.1, "collides": true, {} }})", kLeavesBurn);
    const DataAssetHandle spray = content.Add(
        "asset://spray.sdata", std::format(R"({{ "emitters": [ {}, {}, {}, {} ] }})", striking, wandering, wandering, striking));
    (void)content.Runtime.Enqueue(
        { .Effect = spray, .Point = Vec3d(-1.0f, 0.0f, 0.5f), .Normal = Vec3d(0.0f, 0.0f, -1.0f), .Seed = 11 });
    (void)content.Runtime.Enqueue(
        { .Effect = spray, .Point = Vec3d(1.0f, 0.0f, 0.5f), .Normal = Vec3d(0.0f, 0.0f, -1.0f), .Seed = 12 });
    std::vector<ParticleContactMark> left;
    for (int frame = 0; frame < 20; ++frame)
    {
        content.Runtime.Update(content.Effects, 1.0 / 60.0, { .Collision = &physics.Queries, .Jobs = jobs });
        const std::span<const ParticleContactMark> marks = content.Runtime.ContactMarks();
        left.insert(left.end(), marks.begin(), marks.end());
    }
    EXPECT_GE(content.StateBytes().Wanderers, ParticleRuntime::kParallelWanderers) << "enough wander to use the workers";
    return left;
}

bool AreTheSameMark(const ParticleContactMark& one, const ParticleContactMark& other)
{
    return one.Mark == other.Mark && one.Place.Point == other.Place.Point && one.Place.Normal == other.Place.Normal
        && one.Place.Seed == other.Place.Seed && one.Place.Scale == other.Place.Scale
        && one.Place.Target == other.Place.Target;
}
} // namespace

TEST(ParticleContactMarks, AnyNumberOfWorkersLeavesTheSameOnesInTheSameOrder)
{
    for (const std::uint32_t mostMarks : { 1000u, 8u })
    {
        const std::vector<ParticleContactMark> serial = MarksLeftWith(nullptr, mostMarks);
        ASSERT_GT(serial.size(), 50u);
        for (const std::uint32_t workers : { 0u, 1u, 3u, 8u })
        {
            JobSystem jobs(workers);
            EXPECT_TRUE(std::ranges::equal(MarksLeftWith(&jobs, mostMarks), serial, AreTheSameMark))
                << workers << " workers, at most " << mostMarks << " a frame";
        }
    }
}
