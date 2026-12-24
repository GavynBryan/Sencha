// The preview: same seed and ticks give the same particles; restart, step and
// speed follow the clock; solo keeps an emitter's particles; edits reach it;
// closing leaves nothing playing and the resident asset untouched.

#include "ParticleAuthoringFixture.h"

#include "authoring/ParticleEmitterEdits.h"
#include "authoring/ParticlePreviewControls.h"
#include "authoring/ParticlePreviewMarks.h"
#include "authoring/ParticlePreviewSession.h"
#include "data/JsonObjectEdit.h"

#include <math/Mat.h>
#include <render/CameraProjection.h>
#include <render/extract/Camera.h>
#include <render/extract/ParticleExtraction.h>

#include <algorithm>
#include <vector>

namespace
{
struct Particle
{
    std::uint32_t Emitter = 0;
    float X = 0.0f;
    float Y = 0.0f;
    float Z = 0.0f;

    friend bool operator==(const Particle&, const Particle&) = default;
};

std::vector<Particle> ParticlesOf(const ParticleRuntime& runtime)
{
    std::vector<Particle> particles;
    const ParticleColumnsView columns = runtime.Blocks().Columns();
    runtime.ForEachEmitter([&](const ParticleEmitterView& view) {
        runtime.ForEachRun(view.State, [&](std::size_t first, std::uint32_t count) {
            for (std::size_t index = first; index < first + count; ++index)
                particles.push_back({ view.Emitter, columns.PositionX[index], columns.PositionY[index],
                                      columns.PositionZ[index] });
        });
    });
    return particles;
}

std::uint32_t CountOf(const ParticleRuntime& runtime, std::uint32_t emitter)
{
    std::uint32_t count = 0;
    runtime.ForEachEmitter([&](const ParticleEmitterView& view) {
        if (view.Emitter == emitter)
            count += view.State.Count;
    });
    return count;
}

struct ParticlePreviewSessionTest : ParticleAuthoringFixture
{
    [[nodiscard]] std::unique_ptr<ParticlePreviewSession> Session()
    {
        auto session = std::make_unique<ParticlePreviewSession>(Assets, Logging, Store.RootProvider());
        EXPECT_TRUE(session->Show(kEffect, Bench->Effect()->Root())) << session->Error();
        return session;
    }

    static void Steps(ParticlePreviewSession& session, int count)
    {
        for (int step = 0; step < count; ++step)
            session.Step();
    }

    [[nodiscard]] JsonValue WithFlashBurst(double count) const
    {
        JsonValue root = RootCopy();
        JsonValue& flash = FindMember(*FindMember(root, "data"), "emitters")->AsArray()[0];
        SetMember(flash, "bursts", JsonValue(JsonValue::Array{ JsonValue(JsonValue::Object{ { "count", JsonValue(count) } }) }));
        return root;
    }
};
} // namespace

TEST_F(ParticlePreviewSessionTest, TheSameSeedAndTicksGiveTheSameParticles)
{
    const std::unique_ptr<ParticlePreviewSession> first = Session();
    const std::unique_ptr<ParticlePreviewSession> second = Session();
    first->SetMotion(ParticlePreviewMotion::Circle, 2.0f, 4.0f);
    second->SetMotion(ParticlePreviewMotion::Circle, 2.0f, 4.0f);
    Steps(*first, 40);
    Steps(*second, 40);
    EXPECT_EQ(first->Now(), 40u);
    EXPECT_GT(first->Runtime().LiveParticles(), 0u);
    EXPECT_EQ(ParticlesOf(first->Runtime()), ParticlesOf(second->Runtime()));

    second->SetSeed(99);
    EXPECT_EQ(second->Now(), 40u) << "a paused preview replays its tick with the new seed";
    EXPECT_NE(ParticlesOf(first->Runtime()), ParticlesOf(second->Runtime())) << "another seed, other particles";
}

TEST_F(ParticlePreviewSessionTest, RestartPlaysTheSameTicksAgainFromZero)
{
    const std::unique_ptr<ParticlePreviewSession> session = Session();
    Steps(*session, 30);
    const std::vector<Particle> at30 = ParticlesOf(session->Runtime());
    session->Restart();
    EXPECT_EQ(session->Now(), 0u);
    EXPECT_EQ(session->History().size(), 1u) << "tick zero has run";
    Steps(*session, 30);
    EXPECT_EQ(ParticlesOf(session->Runtime()), at30);

    session->RunTo(12);
    EXPECT_EQ(session->Now(), 12u) << "running back is a replay from zero";
    const std::vector<Particle> at12 = ParticlesOf(session->Runtime());
    session->Restart();
    Steps(*session, 12);
    EXPECT_EQ(ParticlesOf(session->Runtime()), at12);
}

TEST_F(ParticlePreviewSessionTest, ASingleStepIsOneTickOfItsOwnLength)
{
    const std::unique_ptr<ParticlePreviewSession> session = Session();
    EXPECT_EQ(session->Now(), 0u);
    EXPECT_EQ(session->Runtime().LiveParticles(), 23u) << "both bursts show the tick they start";
    session->Step();
    EXPECT_EQ(session->Now(), 1u);
    EXPECT_DOUBLE_EQ(session->Seconds(), 1.0 / ParticlePreviewSession::kTickRate);
    EXPECT_FLOAT_EQ(session->Runtime().LastUpdate().SteppedSeconds, 1.0f / ParticlePreviewSession::kTickRate);
    EXPECT_FLOAT_EQ(session->Runtime().LastUpdate().DroppedSeconds, 0.0f);
}

TEST_F(ParticlePreviewSessionTest, SpeedSchedulesTicksAndNeverChangesThem)
{
    const std::unique_ptr<ParticlePreviewSession> fast = Session();
    const std::unique_ptr<ParticlePreviewSession> steady = Session();
    ASSERT_TRUE(fast->SetSpeed(2.0));
    fast->Play();
    fast->Advance(10.0 / ParticlePreviewSession::kTickRate);
    EXPECT_EQ(fast->Now(), 8u) << "twenty ticks were due; a call runs at most eight";
    Steps(*steady, 8);
    EXPECT_EQ(ParticlesOf(fast->Runtime()), ParticlesOf(steady->Runtime()));
    EXPECT_FALSE(fast->SetSpeed(0.0));
    EXPECT_FALSE(fast->SetSpeed(9.0));
    fast->Pause();
    fast->Advance(1.0);
    EXPECT_EQ(fast->Now(), 8u) << "a paused preview does not move";
}

TEST_F(ParticlePreviewSessionTest, SoloPlaysOneEmitterWithTheParticlesItHasInTheWhole)
{
    const std::unique_ptr<ParticlePreviewSession> whole = Session();
    const std::unique_ptr<ParticlePreviewSession> solo = Session();
    solo->SetSolo(1);
    Steps(*whole, 20);
    Steps(*solo, 20);
    EXPECT_GT(CountOf(whole->Runtime(), 0), 0u);
    EXPECT_EQ(CountOf(solo->Runtime(), 0), 0u) << "the other emitter is silent";
    std::vector<Particle> sparks = ParticlesOf(whole->Runtime());
    std::erase_if(sparks, [](const Particle& particle) { return particle.Emitter != 1; });
    EXPECT_EQ(ParticlesOf(solo->Runtime()), sparks);
    solo->SetSolo(std::nullopt);
    EXPECT_EQ(ParticlesOf(solo->Runtime()), ParticlesOf(whole->Runtime()));
}

TEST_F(ParticlePreviewSessionTest, AnEditReachesThePreview)
{
    const std::unique_ptr<ParticlePreviewSession> session = Session();
    EXPECT_EQ(CountOf(session->Runtime(), 0), 3u);
    session->Play();
    ASSERT_TRUE(session->Show(kEffect, WithFlashBurst(9)));
    EXPECT_EQ(session->Now(), 0u) << "a playing preview plays the edit from zero";
    EXPECT_EQ(CountOf(session->Runtime(), 0), 9u);

    session->Pause();
    Steps(*session, 10);
    ASSERT_TRUE(session->Show(kEffect, WithFlashBurst(5)));
    EXPECT_EQ(session->Now(), 10u) << "a paused one shows the same tick with the edit";
    EXPECT_EQ(CountOf(session->Runtime(), 0), 5u);

    JsonValue broken = WithFlashBurst(5);
    SetMember(FindMember(*FindMember(broken, "data"), "emitters")->AsArray()[0], "angle", JsonValue(30.0));
    EXPECT_FALSE(session->Show(kEffect, broken));
    EXPECT_NE(session->Error().find("angle"), std::string::npos) << session->Error();
    EXPECT_TRUE(session->IsOpen()) << "what played keeps playing";
    EXPECT_EQ(CountOf(session->Runtime(), 0), 5u);
}

TEST_F(ParticlePreviewSessionTest, AFinishedEffectPlaysAgainWhileLooping)
{
    const std::unique_ptr<ParticlePreviewSession> session = Session();
    session->SetLoop(false);
    Steps(*session, 3 * ParticlePreviewSession::kTickRate);
    EXPECT_EQ(session->Runtime().ActiveEffects(), 0u) << "the effect ended";
    session->SetLoop(true);
    session->Step();
    EXPECT_EQ(session->Runtime().ActiveEffects(), 1u);
    EXPECT_GT(session->Runtime().LiveParticles(), 0u);
}

TEST_F(ParticlePreviewSessionTest, AMovingEmitterDrawsATrail)
{
    const std::optional<JsonValue> root = JsonParse(
        R"({ "type": "particle.effect", "version": 1, "data": { "emitters": [ { "per_metre": 10, "lifetime": [1, 1] } ] } })");
    ASSERT_TRUE(root.has_value());
    ParticlePreviewSession still(Assets, Logging);
    ParticlePreviewSession moving(Assets, Logging);
    moving.SetMotion(ParticlePreviewMotion::Line, 4.0f, 6.0f);
    ASSERT_TRUE(still.Show("asset://effects/trail.sdata", *root)) << still.Error();
    ASSERT_TRUE(moving.Show("asset://effects/trail.sdata", *root)) << moving.Error();
    Steps(still, 30);
    Steps(moving, 30);
    EXPECT_EQ(still.Runtime().LiveParticles(), 0u) << "still, distance emission spawns nothing";
    EXPECT_NEAR(static_cast<float>(moving.Runtime().LiveParticles()), 30.0f, 1.0f)
        << "half a second at 6 m/s is 3 m, ten a metre";
    EXPECT_GT(moving.Frame().Origin.Magnitude(), 0.0f);
}

// The preview's extraction is the game's: a moving ribbon is drawn as joints
// through its particles to the emitter.
TEST_F(ParticlePreviewSessionTest, AMovingRibbonIsDrawnToItsEmitter)
{
    const std::optional<JsonValue> root = JsonParse(R"({ "type": "particle.effect", "version": 1, "data": { "emitters": [
        { "render": "ribbon", "per_metre": 10, "lifetime": [1, 1] } ] } })");
    ASSERT_TRUE(root.has_value());
    ParticlePreviewSession moving(Assets, Logging);
    moving.SetMotion(ParticlePreviewMotion::Line, 4.0f, 6.0f);
    ASSERT_TRUE(moving.Show("asset://effects/ribbon.sdata", *root)) << moving.Error();
    Steps(moving, 30);
    CameraRenderData camera;
    camera.Position = Vec3d(0.0f, 3.0f, 10.0f);
    camera.View = Mat4::MakeLookAt(camera.Position, Vec3d::Zero(), Vec3d::Up());
    camera.Projection = MakeVulkanPerspective(1.2f, 1.0f, 0.1f, 100.0f);
    camera.ViewProjection = camera.Projection * camera.View;
    camera.ViewFrustum = Frustum::FromViewProjection(camera.ViewProjection);
    ParticleExtractor extractor;
    ParticleRenderFrame frame;
    extractor.Extract(moving.Runtime(), camera, nullptr, 65536, frame);
    ASSERT_EQ(frame.Instances.size(), moving.Runtime().LiveParticles() + 1u);
    const ParticleRenderInstance& head = frame.Instances.back();
    EXPECT_NEAR((Vec3d(head.Position[0], head.Position[1], head.Position[2]) - moving.Frame().Origin).Magnitude(), 0.0f,
                1.0e-4f);
    EXPECT_EQ(head.Appearance >> 28 & 3u, static_cast<std::uint32_t>(ParticleQuadShape::Ribbon));
}

TEST_F(ParticlePreviewSessionTest, CollidingParticlesStrikeThePreviewsGroundWhileItIsShown)
{
    const std::optional<JsonValue> root = JsonParse(R"({ "type": "particle.effect", "version": 1, "data": { "emitters": [
        { "bursts": [ { "count": 6 } ], "lifetime": [3, 3], "shape": "cone", "angle": 30, "speed": [2, 3],
          "gravity": 1, "collides": true, "on_contact": "stop" } ] } })");
    ASSERT_TRUE(root.has_value());
    ParticlePreviewSession preview(Assets, Logging);
    ASSERT_TRUE(preview.Show("asset://effects/drop.sdata", *root)) << preview.Error();
    Steps(preview, 90);
    std::vector<Particle> particles = ParticlesOf(preview.Runtime());
    ASSERT_EQ(particles.size(), 6u);
    for (const Particle& particle : particles)
        EXPECT_NEAR(particle.Y, kParticleContactSeparation + 0.05f, 1.0e-3f)
            << "come to rest on the ground, half their default 0.1 m size above it";
    EXPECT_EQ(preview.History().back().RaysCast, 0u) << "resting, they cast no rays";

    preview.SetGround(false);
    particles = ParticlesOf(preview.Runtime());
    ASSERT_EQ(particles.size(), 6u);
    for (const Particle& particle : particles)
        EXPECT_LT(particle.Y, -1.0f) << "the same tick replayed with the ground hidden: nothing stopped them";

    preview.SetGround(true);
    preview.SetSpace(ParticleSimulationSpace::Local);
    preview.Step();
    EXPECT_TRUE(preview.History().back().LocalCollisionRefused) << "a colliding effect plays only in world space";
    EXPECT_EQ(preview.Runtime().LiveParticles(), 0u);
}

TEST_F(ParticlePreviewSessionTest, TheReadoutSaysThatMarksAreNotShown)
{
    const auto write = [&](const char* relative, const char* text) {
        std::filesystem::create_directories((Root / relative).parent_path());
        std::ofstream(Root / relative) << text;
    };
    write("materials/burn.smat", R"({ "version": 2, "alpha_mode": "decal" })");
    write("marks/burn.sdata",
          R"({ "type": "decal.mark", "version": 1, "data": { "material": "asset://materials/burn.smat" } })");
    (void)ScanAssetsDirectory(Root.generic_string(), Assets.Registry, Assets.Assets.Kinds());
    const std::optional<JsonValue> root = JsonParse(R"({ "type": "particle.effect", "version": 1, "data": { "emitters": [
        { "bursts": [ { "count": 6 } ], "lifetime": [3, 3], "gravity": 1, "collides": true, "on_contact": "stop",
          "shape": "cone", "angle": 0, "speed": [2, 2], "contact_mark": "asset://marks/burn.sdata" } ] } })");
    ASSERT_TRUE(root.has_value());
    ParticlePreviewSession preview(Assets, Logging);
    ASSERT_TRUE(preview.Show("asset://effects/drop.sdata", *root)) << preview.Error();

    const ParticlePreviewReadout readout(preview);
    const auto saysSo = [&] {
        const std::vector<PropertyNode> nodes = readout.Nodes();
        return std::ranges::any_of(nodes, [](const PropertyNode& node) { return node.Key == "readout.mark"; });
    };
    preview.Step();
    EXPECT_FALSE(saysSo()) << "they are still in the air";
    for (int step = 0; step < 90 && preview.History().back().Contacts == 0; ++step)
        preview.Step();
    EXPECT_EQ(preview.History().back().ContactMarksNotShown, 6u);
    EXPECT_TRUE(saysSo());
}

TEST_F(ParticlePreviewSessionTest, ClosingLeavesNothingPlayingAndTheResidentAssetUntouched)
{
    EXPECT_FALSE(Assets.DataAssets.Find(kEffect).IsValid());
    const std::unique_ptr<ParticlePreviewSession> session = Session();
    Steps(*session, 10);
    EXPECT_FALSE(Assets.DataAssets.Find(kEffect).IsValid()) << "the preview stages into a cache of its own";
    session->Close();
    EXPECT_FALSE(session->IsOpen());
    EXPECT_EQ(session->Runtime().ActiveEffects(), 0u);
    EXPECT_EQ(session->Runtime().LiveParticles(), 0u);
    EXPECT_EQ(session->Runtime().ResidentEffects(), 0u) << "its lease on the effect is let go";
    session->Step();
    EXPECT_EQ(session->Now(), 0u) << "a closed preview runs nothing";
}

TEST_F(ParticlePreviewSessionTest, TheMarksOutlineTheBoundsAndStayNearTheEmitter)
{
    const std::unique_ptr<ParticlePreviewSession> session = Session();
    Steps(*session, 10);
    ASSERT_NE(session->Compiled(), nullptr);
    const Aabb3d bounds = session->Bounds();
    ASSERT_TRUE(bounds.IsValid());
    const auto onCorner = [&](const Vec3d& point) {
        for (int axis = 0; axis < 3; ++axis)
            if (point[axis] != bounds.Min[axis] && point[axis] != bounds.Max[axis])
                return false;
        return true;
    };
    const std::vector<EditorLineSegment> box = ParticlePreviewMarks(
        *session->Compiled(), session->Frame(), bounds, { .Ground = false, .Shapes = false, .Bounds = true });
    ASSERT_FALSE(box.empty());
    for (const EditorLineSegment& segment : box)
        EXPECT_TRUE(onCorner(segment.A) && onCorner(segment.B)) << "the bounds are drawn as their box";
    const std::vector<EditorLineSegment> shapes = ParticlePreviewMarks(
        *session->Compiled(), session->Frame(), bounds, { .Ground = false, .Shapes = true, .Bounds = false });
    ASSERT_FALSE(shapes.empty());
    for (const EditorLineSegment& segment : shapes)
        EXPECT_LE((segment.B - session->Frame().Origin).Magnitude(), 2.0f + 1e-4f)
            << "each shape reaches as far as its particles go in their first quarter second, at most 2 m";
    EXPECT_TRUE(ParticlePreviewMarks(*session->Compiled(), session->Frame(), Aabb3d::Empty(),
                                     { .Ground = false, .Shapes = false, .Bounds = true })
                    .empty())
        << "nothing covered, no box";
}
