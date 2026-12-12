// Level of detail by instance kind (docs/particles/runtime.md): a paused anchored
// instance holds still while nothing it could draw may be seen and resumes where
// it stopped; far away it emits its far rate; a transient one always simulates.

#include "ParticleTestContent.h"

#include <core/hash/SplitMix64.h>
#include <particles/ParticleBounds.h>
#include <render/extract/ParticleExtraction.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <format>
#include <limits>
#include <span>
#include <vector>

namespace
{
constexpr double kFrame = 0.05;
constexpr const char* kVent = R"({ "emitters": [ { "max_particles": 256, "rate": 40, "lifetime": [1, 1],
    "shape": "cone", "angle": 20, "speed": [1, 2], "size": [0.2, 0.2] } ] })";

const Vec3d kVentAt(0.0f, 0.0f, -20.0f);
// From the origin, the vent straight ahead or straight behind.
const CameraRenderData kFacing = ParticleTestContent::CameraLooking(Vec3d::Zero(), Vec3d(0.0f, 0.0f, -1.0f));
const CameraRenderData kAway = ParticleTestContent::CameraLooking(Vec3d::Zero(), Vec3d(0.0f, 0.0f, 1.0f));

std::string WithDetail(std::string_view detail)
{
    std::string json(kVent);
    if (!detail.empty())
        json.insert(json.rfind('}'), std::format(", {}", detail));
    return json;
}

// One frame of anchored instances placed where they stand, seen from `camera`.
void Frame(ParticleTestContent& content, const std::vector<std::pair<ParticleEffectHandle, Vec3d>>& placed,
           const CameraRenderData& camera, double seconds = kFrame)
{
    const ParticleViewer viewer = ParticleTestContent::ViewerOf(camera);
    content.Runtime.Admit(content.Effects);
    for (const auto& [handle, at] : placed)
        content.Runtime.Place(handle, ParticleTestContent::FrameAt(at), 0);
    content.Runtime.Advance(content.Effects, seconds, { .Viewers = std::span<const ParticleViewer>(&viewer, 1) });
}

struct Snapshot
{
    std::vector<float> Values;
    bool operator==(const Snapshot&) const = default;
};

Snapshot Particles(const ParticleTestContent& content)
{
    Snapshot snapshot;
    content.ForEachParticle([&](const ParticleEmitterView& view, std::size_t index) {
        const ParticleColumnsView columns = content.Runtime.Blocks().Columns();
        snapshot.Values.insert(snapshot.Values.end(), { columns.PositionX[index], columns.PositionY[index],
                                                        columns.PositionZ[index], columns.Age[index],
                                                        static_cast<float>(view.State.Age) });
    });
    return snapshot;
}

ParticleActivity ActivityOf(const ParticleTestContent& content, ParticleEffectHandle handle)
{
    const ParticleEffectInstance* instance = content.Runtime.Find(handle);
    return instance != nullptr ? instance->Activity : ParticleActivity::Stepping;
}
} // namespace

TEST(ParticleDetail, APlacedEmitterPausesWhileNothingItCouldDrawIsInViewAndResumesWhereItStopped)
{
    ParticleTestContent content;
    const ParticleEffectHandle vent = content.Hold(content.Add("asset://fx/vent.sdata", kVent), kVentAt, 1,
                                                   ParticleSimulationSpace::World, ParticleInstanceKind::Placed);
    for (int frame = 0; frame < 30; ++frame)
        Frame(content, { { vent, kVentAt } }, kFacing);
    ASSERT_GT(content.Runtime.LiveParticles(), 30u);
    EXPECT_EQ(content.Runtime.LastUpdate().EffectsPaused, 0u) << "seen, so stepped";

    Frame(content, { { vent, kVentAt } }, kAway);
    EXPECT_EQ(ActivityOf(content, vent), ParticleActivity::Paused) << "the camera turned away from everything it could draw";
    const Snapshot left = Particles(content);
    for (int frame = 0; frame < 40; ++frame)
    {
        Frame(content, { { vent, kVentAt } }, kAway);
        EXPECT_EQ(content.Runtime.LastUpdate().EffectsPaused, 1u);
        EXPECT_EQ(content.Runtime.LastUpdate().Spawned, 0u);
        EXPECT_EQ(content.Runtime.LastUpdate().Expired, 0u) << "two seconds unseen, longer than a particle lives";
    }
    EXPECT_EQ(Particles(content), left) << "nothing moved, aged or emitted: the time unseen is dropped";
    ParticleExtractor extractor;
    ParticleRenderFrame drawn;
    extractor.Extract(content.Runtime, kAway, nullptr, std::numeric_limits<std::uint32_t>::max(), drawn);
    EXPECT_EQ(drawn.EmittersCulled, 1u) << "a paused emitter is never drawn";

    Frame(content, { { vent, kVentAt } }, kFacing);
    EXPECT_EQ(ActivityOf(content, vent), ParticleActivity::Stepping);
    EXPECT_GT(content.Runtime.LastUpdate().Spawned, 0u) << "seen again, it carries on where it stopped";
    EXPECT_NE(Particles(content), left);
}

TEST(ParticleDetail, EachKindHasItsOwnDefaultAndAnEffectMayChooseAnother)
{
    struct Case
    {
        const char* Detail;
        ParticleInstanceKind Kind;
        bool Pauses;
        const char* Why;
    };
    const Case cases[] = {
        { "", ParticleInstanceKind::Placed, true, "a placed emitter pauses by default" },
        { "", ParticleInstanceKind::Held, false, "an attached effect's timing is the game's, so it simulates" },
        { R"("when_unseen": "pause")", ParticleInstanceKind::Held, true, "unless its effect says pause" },
        { R"("when_unseen": "simulate")", ParticleInstanceKind::Placed, false, "and a placed one may say simulate" },
    };
    for (const Case& test : cases)
    {
        ParticleTestContent content;
        const DataAssetHandle effect = content.Add("asset://fx/vent.sdata", WithDetail(test.Detail));
        const ParticleEffectHandle handle =
            content.Hold(effect, kVentAt, 1, ParticleSimulationSpace::World, test.Kind);
        Frame(content, { { handle, kVentAt } }, kFacing);
        Frame(content, { { handle, kVentAt } }, kAway);
        EXPECT_EQ(ActivityOf(content, handle) == ParticleActivity::Paused, test.Pauses) << test.Why;
    }

    ParticleTestContent content;
    const DataAssetHandle burst = content.Add("asset://fx/burst.sdata", R"({ "emitters": [ { "max_particles": 64,
        "rate": 40, "duration": 5, "lifetime": [1, 1], "speed": [1, 2], "size": [0.2, 0.2] } ],
        "when_unseen": "pause" })");
    const ParticleEffectHandle transient = content.Emit(burst, kVentAt);
    for (int frame = 0; frame < 10; ++frame)
        Frame(content, {}, kAway);
    EXPECT_EQ(ActivityOf(content, transient), ParticleActivity::Stepping)
        << "a transient instance runs to its end whatever its effect says";
    EXPECT_GT(content.Runtime.LastUpdate().Spawned, 0u);
}

TEST(ParticleDetail, PausingIsOffWithItsSettingOrWithNoViewer)
{
    ParticleTestContent content;
    const ParticleEffectHandle vent = content.Hold(content.Add("asset://fx/vent.sdata", kVent), kVentAt, 1,
                                                   ParticleSimulationSpace::World, ParticleInstanceKind::Placed);
    content.Runtime.Settings.PauseUnseen = false;
    Frame(content, { { vent, kVentAt } }, kAway);
    EXPECT_EQ(ActivityOf(content, vent), ParticleActivity::Stepping) << "particles.pause_unseen off";
    content.Runtime.Settings.PauseUnseen = true;
    content.Follow(vent, kVentAt, kFrame);
    EXPECT_EQ(ActivityOf(content, vent), ParticleActivity::Stepping) << "no camera: a preview, a test, a frame with no view";
    EXPECT_GT(content.Runtime.LastUpdate().Spawned, 0u);
}

TEST(ParticleDetail, AHiddenPlacedInstanceIsNeverPausedSoItsParticlesAgeOutAndItRetires)
{
    ParticleTestContent content;
    const ParticleEffectHandle vent = content.Hold(content.Add("asset://fx/vent.sdata", kVent), kVentAt, 1,
                                                   ParticleSimulationSpace::World, ParticleInstanceKind::Placed);
    for (int frame = 0; frame < 10; ++frame)
        Frame(content, { { vent, kVentAt } }, kFacing);
    ASSERT_GT(content.Runtime.LiveParticles(), 0u);
    for (int frame = 0; frame < 30 && content.Runtime.Contains(vent); ++frame)
        Frame(content, {}, kAway);
    EXPECT_FALSE(content.Runtime.Contains(vent)) << "its zone went dormant: its particles aged out and it retired";
    EXPECT_EQ(content.Runtime.LiveParticles(), 0u);
}

// A fountain whose origin is below the view still sends its particles up
// through it: what it could spawn counts, not only what it holds.
TEST(ParticleDetail, AnInstanceWhoseSpawnsCouldReachTheViewIsSeen)
{
    ParticleTestContent content;
    const DataAssetHandle fountain = content.Add("asset://fx/fountain.sdata", R"({ "emitters": [ {
        "max_particles": 512, "rate": 60, "lifetime": [2, 2], "shape": "cone", "angle": 5, "speed": [28, 30],
        "gravity": 1, "size": [0.3, 0.3] } ] })");
    const Vec3d below(0.0f, -30.0f, -20.0f);
    const ParticleEffectHandle handle =
        content.Hold(fountain, below, 1, ParticleSimulationSpace::World, ParticleInstanceKind::Placed);
    ASSERT_FALSE(kFacing.ViewFrustum.ContainsPoint(below));
    ParticleExtractor extractor;
    ParticleRenderFrame drawn;
    std::uint32_t visible = 0;
    for (int frame = 0; frame < 40; ++frame)
    {
        Frame(content, { { handle, below } }, kFacing);
        EXPECT_EQ(ActivityOf(content, handle), ParticleActivity::Stepping) << "frame " << frame;
        extractor.Extract(content.Runtime, kFacing, nullptr, std::numeric_limits<std::uint32_t>::max(), drawn);
        visible = std::max(visible, drawn.ParticlesVisible);
    }
    EXPECT_GT(visible, 0u) << "and its plume is drawn rising through the view";
}

// Two runtimes play the same still placed emitters from the same cameras, one
// pausing and one simulating: whenever the first pauses an instance, the
// second's twin of it has no quad that could be in view.
TEST(ParticleDetail, PausingHidesNothingASimulatedTwinWouldShow)
{
    const char* const effects[] = {
        kVent,
        R"({ "emitters": [ { "max_particles": 256, "rate": 30, "lifetime": [1.5, 3], "shape": "sphere", "radius": 2,
             "speed": [0.5, 4], "drag": 0.8, "wind": 1, "turbulence": 0.5, "size": [0.3, 1.2],
             "size_over_life": [ { "at": 0, "value": 0.5 }, { "at": 1, "value": 2 } ] } ] })",
        R"({ "emitters": [ { "max_particles": 128, "bursts": [ { "count": 40 } ], "loop": true, "duration": 1.5,
             "lifetime": [0.5, 1.4], "shape": "cone", "angle": 60, "speed": [6, 14], "gravity": 1, "size": [0.05, 0.1],
             "facing": "velocity", "stretch": 0.05, "max_stretch": 0.6 } ] })",
        R"({ "emitters": [ { "max_particles": 64, "bursts": [ { "time": 0.5, "count": 30 } ], "lifetime": [4, 4],
             "speed": [1, 3], "drag": 0.2, "size": [0.4, 0.4], "facing": "flat" } ] })",
    };
    ParticleTestContent pausing;
    ParticleTestContent simulating;
    simulating.Runtime.Settings.PauseUnseen = false;
    std::vector<std::pair<ParticleEffectHandle, Vec3d>> paused, twins;
    std::uint64_t random = 5;
    const auto unit = [&] { return static_cast<float>(SplitMix64(random) >> 40) / 16777216.0f; };
    std::vector<Vec3d> spots;
    for (std::size_t n = 0; n < 24; ++n)
        spots.emplace_back(unit() * 300.0f - 150.0f, unit() * 10.0f - 5.0f, unit() * 300.0f - 150.0f);
    // Started in one frame, as the placement sweep starts a level's emitters.
    for (auto [content, placed] : { std::pair{ &pausing, &paused }, std::pair{ &simulating, &twins } })
    {
        for (std::size_t n = 0; n < std::size(effects); ++n)
            (void)content->Add(std::format("asset://fx/effect_{}.sdata", n), effects[n]);
        for (std::size_t n = 0; n < spots.size(); ++n)
            EXPECT_TRUE(content->Runtime.Enqueue(
                { .Effect = content->Effects.Find(std::format("asset://fx/effect_{}.sdata", n % std::size(effects))),
                  .Seed = n + 1, .Kind = ParticleInstanceKind::Placed,
                  .Anchor = { .Entity = EntityId{ static_cast<EntityIndex>(n + 1), 1 } } }));
        content->Runtime.Admit(content->Effects);
        ASSERT_EQ(content->Runtime.Started().size(), spots.size());
        for (std::size_t n = 0; n < spots.size(); ++n)
            placed->emplace_back(content->Runtime.Started()[n], spots[n]);
    }
    const Vec3d wind(2.0f, 0.0f, 1.0f);
    std::uint32_t pausedFrames = 0;
    for (int frame = 0; frame < 240; ++frame)
    {
        const float yaw = static_cast<float>(frame) * 0.07f + (frame % 50 == 0 ? unit() * 3.0f : 0.0f);
        const Vec3d eye(std::sin(yaw * 0.3f) * 10.0f, 2.0f, std::cos(yaw * 0.3f) * 10.0f);
        const CameraRenderData camera =
            ParticleTestContent::CameraLooking(eye, eye + Vec3d(std::sin(yaw), -0.1f, std::cos(yaw)), 16.0f / 9.0f);
        const ParticleViewer viewer = ParticleTestContent::ViewerOf(camera);
        for (auto [content, placed] : { std::pair{ &pausing, &paused }, std::pair{ &simulating, &twins } })
        {
            content->Runtime.Admit(content->Effects);
            for (const auto& [handle, at] : *placed)
                content->Runtime.Place(handle, ParticleTestContent::FrameAt(at), 0);
            content->Runtime.Advance(content->Effects, 1.0 / 30.0, { .Wind = wind, .Viewers = std::span<const ParticleViewer>(&viewer, 1) });
        }
        for (std::size_t n = 0; n < paused.size(); ++n)
        {
            if (ActivityOf(pausing, paused[n].first) != ParticleActivity::Paused)
                continue;
            ++pausedFrames;
            const ParticleEffectInstance* twin = simulating.Runtime.Find(twins[n].first);
            ASSERT_NE(twin, nullptr);
            const ParticleEffect& effect =
                *simulating.Effects.TryGet<ParticleEffect>(simulating.Runtime.EffectOf(*twin), kParticleEffectType);
            const ParticleColumnsView columns = simulating.Runtime.Blocks().Columns();
            for (std::uint32_t emitter = 0; emitter < twin->EmitterCount; ++emitter)
            {
                const float reach = effect.Emitters[emitter].MaxReach;
                simulating.Runtime.ForEachRun(twin->Emitters[emitter], [&](std::size_t first, std::uint32_t count) {
                    for (std::size_t p = first; p < first + count; ++p)
                    {
                        const Vec3d at(columns.PositionX[p], columns.PositionY[p], columns.PositionZ[p]);
                        const Vec3d margin(reach, reach, reach);
                        ASSERT_FALSE(camera.ViewFrustum.IntersectsAabb(Aabb3d(at - margin, at + margin)))
                            << "frame " << frame << ": instance " << n << " paused while its twin shows a particle";
                    }
                });
            }
        }
    }
    EXPECT_GT(pausedFrames, 2000u) << "the cameras leave most emitters unseen most of the time";
}

// The largest distance between neighbouring particles along x.
float WidestGapAlongX(const ParticleTestContent& content)
{
    std::vector<float> xs;
    content.ForEachParticle([&](const ParticleEmitterView&, std::size_t index) {
        xs.push_back(content.Runtime.Blocks().Columns().PositionX[index]);
    });
    std::sort(xs.begin(), xs.end());
    float widest = 0.0f;
    for (std::size_t n = 1; n < xs.size(); ++n)
        widest = std::max(widest, xs[n] - xs[n - 1]);
    return widest;
}

constexpr const char* kLongTrail = R"({ "emitters": [ { "max_particles": 4096, "per_metre": 4,
    "lifetime": [5, 5], "size": [0.1, 0.1] } ] })";

// A placed trail inheriting no velocity, flying out of view and back: by
// default it keeps laying its path while unseen, so there is no gap where it
// flew (docs/particles/runtime.md, "Pausing what cannot be seen").
TEST(ParticleDetail, AMovingPlacedTrailKeepsLayingItsPathWhileUnseen)
{
    ParticleTestContent content;
    const DataAssetHandle trail = content.Add("asset://fx/trail.sdata", kLongTrail);
    Vec3d at(-8.0f, 0.0f, -10.0f);
    const ParticleEffectHandle bolt = content.Hold(trail, at, 1, ParticleSimulationSpace::World, ParticleInstanceKind::Placed);
    for (int frame = 0; frame < 12; ++frame)
    {
        at.X += 1.0f;
        Frame(content, { { bolt, at } }, frame < 4 ? kFacing : kAway);
        EXPECT_EQ(ActivityOf(content, bolt), ParticleActivity::Stepping) << "frame " << frame << ": it is moving";
    }
    Frame(content, { { bolt, at } }, kFacing);
    EXPECT_EQ(content.Runtime.LiveParticles(), 48u) << "four a metre over the twelve metres it flew";
    EXPECT_LE(WidestGapAlongX(content), 0.25f + 1.0e-3f) << "no gap where it flew unseen";
}

// Still, the placed default pauses it; the frame it starts moving it steps
// again from where it stood, so its path has no gap at the start either. A
// teleport is not motion: it leaves a paused emitter paused.
TEST(ParticleDetail, APausedStillEmitterStepsFromWhereItStoodOnceItMoves)
{
    ParticleTestContent content;
    const DataAssetHandle trail = content.Add("asset://fx/trail.sdata", kLongTrail);
    Vec3d at(-8.0f, 0.0f, -10.0f);
    const ParticleEffectHandle bolt = content.Hold(trail, at, 1, ParticleSimulationSpace::World, ParticleInstanceKind::Placed);
    const auto place = [&](std::uint32_t serial) {
        const ParticleViewer viewer = ParticleTestContent::ViewerOf(kAway);
        content.Runtime.Admit(content.Effects);
        content.Runtime.Place(bolt, ParticleTestContent::FrameAt(at), serial);
        content.Runtime.Advance(content.Effects, kFrame, { .Viewers = std::span<const ParticleViewer>(&viewer, 1) });
    };
    for (int frame = 0; frame < 3; ++frame)
        place(0);
    EXPECT_EQ(ActivityOf(content, bolt), ParticleActivity::Paused) << "still and unseen";

    at.X += 30.0f;
    place(1);
    EXPECT_EQ(ActivityOf(content, bolt), ParticleActivity::Paused) << "a teleport is not motion";
    const float stood = at.X;
    for (int frame = 0; frame < 4; ++frame)
    {
        at.X += 1.0f;
        place(1);
        EXPECT_EQ(ActivityOf(content, bolt), ParticleActivity::Stepping) << "moving, so it steps";
    }
    EXPECT_EQ(content.Runtime.LiveParticles(), 16u);
    float nearest = std::numeric_limits<float>::max();
    content.ForEachParticle([&](const ParticleEmitterView&, std::size_t index) {
        nearest = std::min(nearest, content.Runtime.Blocks().Columns().PositionX[index]);
    });
    EXPECT_NEAR(nearest, stood + 0.25f, 1.0e-3f) << "its first metre starts where it stood";
    EXPECT_LE(WidestGapAlongX(content), 0.25f + 1.0e-3f);

    for (int frame = 0; frame < 2; ++frame)
        place(1);
    EXPECT_EQ(ActivityOf(content, bolt), ParticleActivity::Paused) << "still again, it pauses again";
}

// An effect that authors pause pauses its moving anchor too: it resumes at its
// emitter, its particles held still with it, and nothing is spawned along the
// path it travelled while paused, as across a jump.
TEST(ParticleDetail, AnAuthoredPauseResumesAMovingTrailAtItsEmitterWithNothingAcrossTheGap)
{
    ParticleTestContent content;
    const DataAssetHandle trail = content.Add("asset://fx/trail.sdata", R"({ "emitters": [ { "max_particles": 4096,
        "per_metre": 4, "lifetime": [0.3, 0.3], "size": [0.1, 0.1] } ], "when_unseen": "pause" })");
    Vec3d at(-8.0f, 0.0f, -10.0f);
    const ParticleEffectHandle bolt = content.Hold(trail, at, 1, ParticleSimulationSpace::World, ParticleInstanceKind::Placed);
    for (int frame = 0; frame < 4; ++frame)
    {
        at.X += 1.0f;
        Frame(content, { { bolt, at } }, kFacing);
    }
    const float pausedAt = at.X;
    const std::uint32_t held = content.Runtime.LiveParticles();
    ASSERT_GT(held, 10u);
    for (int frame = 0; frame < 8; ++frame)
    {
        at.X += 1.0f;
        Frame(content, { { bolt, at } }, kAway);
        EXPECT_EQ(ActivityOf(content, bolt), ParticleActivity::Paused);
    }
    EXPECT_EQ(content.Runtime.LiveParticles(), held) << "its particles held still with it";
    at.X += 1.0f;
    const float resumedAt = at.X;
    Frame(content, { { bolt, at } }, kFacing);
    EXPECT_EQ(ActivityOf(content, bolt), ParticleActivity::Stepping);
    EXPECT_EQ(content.Runtime.LastUpdate().Spawned, 0u) << "the first frame back is a jump";
    at.X += 1.0f;
    Frame(content, { { bolt, at } }, kFacing);
    EXPECT_EQ(content.Runtime.LastUpdate().Spawned, 4u) << "then a metre's worth again";
    content.ForEachParticle([&](const ParticleEmitterView&, std::size_t index) {
        const float x = content.Runtime.Blocks().Columns().PositionX[index];
        EXPECT_TRUE(x <= pausedAt + 1e-3f || x >= resumedAt - 1e-3f) << "nothing along the path travelled unseen: " << x;
    });
}

TEST(ParticleDetail, AFreshPlacedBurstStartedUnseenFiresTheFrameItIsSeen)
{
    ParticleTestContent content;
    const DataAssetHandle effect = content.Add("asset://fx/puff.sdata", R"({ "emitters": [ { "max_particles": 16,
        "bursts": [ { "count": 12 } ], "lifetime": [1, 1], "speed": [0, 1], "size": [0.2, 0.2] } ] })");
    ASSERT_TRUE(content.Runtime.Enqueue({ .Effect = effect, .Seed = 1, .Kind = ParticleInstanceKind::Placed,
                                          .Anchor = { .Entity = EntityId{ 3, 1 } } }));
    content.Runtime.Admit(content.Effects);
    const ParticleEffectHandle puff = content.Runtime.Started().front();
    content.Runtime.Place(puff, ParticleTestContent::FrameAt(kVentAt), 0);
    const ParticleViewer away = ParticleTestContent::ViewerOf(kAway);
    content.Runtime.Advance(content.Effects, kFrame, { .Viewers = std::span<const ParticleViewer>(&away, 1) });
    EXPECT_EQ(ActivityOf(content, puff), ParticleActivity::Paused) << "placed out of view the frame it starts";
    for (int frame = 0; frame < 10; ++frame)
        Frame(content, { { puff, kVentAt } }, kAway);
    EXPECT_EQ(content.Runtime.LiveParticles(), 0u) << "started out of view, it waits at time zero";
    Frame(content, { { puff, kVentAt } }, kFacing);
    EXPECT_EQ(content.Runtime.LiveParticles(), 12u) << "and bursts the frame it can be seen";
}

TEST(ParticleDetail, PastItsFarDistanceAnEffectEmitsItsFarRate)
{
    struct Case
    {
        const char* Detail;
        float Distance;
        float Scale;
        double Share;
        const char* Why;
    };
    const Case cases[] = {
        { R"("far_distance": 50, "far_rate": 0.25)", 10.0f, 1.0f, 1.0, "inside its far distance, its whole rate" },
        { R"("far_distance": 50, "far_rate": 0.25)", 100.0f, 1.0f, 0.25, "past it, its far rate" },
        { R"("far_distance": 50)", 100.0f, 1.0f, 0.0, "a far rate left out stops it" },
        { R"("far_distance": 50, "far_rate": 0.25)", 100.0f, 0.0f, 1.0, "particles.far_distance_scale 0 turns it off" },
        { R"("far_distance": 50, "far_rate": 0.25)", 10.0f, 0.1f, 0.25, "and scales every far distance" },
        { "", 1000.0f, 1.0f, 1.0, "with no far distance, none" },
    };
    for (const Case& test : cases)
    {
        ParticleTestContent content;
        content.Runtime.Settings.FarDistanceScale = test.Scale;
        const std::string json = std::format(R"({{ "emitters": [ {{ "max_particles": 4096, "rate": 200, "lifetime": [5, 5],
            "size": [0.1, 0.1] }}, {{ "max_particles": 4096, "per_metre": 20, "lifetime": [5, 5], "size": [0.1, 0.1] }} ],
            "when_unseen": "simulate"{}{} }})", test.Detail[0] != '\0' ? ", " : "", test.Detail);
        const DataAssetHandle effect = content.Add("asset://fx/far.sdata", json);
        Vec3d at(0.0f, 0.0f, -test.Distance);
        const ParticleEffectHandle held = content.Hold(effect, at, 1);
        std::uint32_t spawned = 0;
        std::uint32_t far = 0;
        for (int frame = 0; frame < 20; ++frame)
        {
            at.X += 0.5f;
            Frame(content, { { held, at } }, kFacing);
            spawned += content.Runtime.LastUpdate().Spawned;
            far += content.Runtime.LastUpdate().EffectsFar;
        }
        // One second: 200 by rate and 20 a metre over ten metres.
        EXPECT_NEAR(static_cast<double>(spawned), 400.0 * test.Share, 2.0) << test.Why;
        EXPECT_EQ(far, test.Share < 1.0 ? 20u : 0u) << test.Why;
    }
}

// A view through a link is a second camera: an instance only it can see is
// seen, and one near only it emits its whole rate.
TEST(ParticleDetail, AnInstanceAnyViewMaySeeIsSeenAndNearestViewDecidesFar)
{
    ParticleTestContent content;
    const DataAssetHandle effect = content.Add("asset://fx/vent.sdata", WithDetail(R"("far_distance": 50, "far_rate": 0.25)"));
    ASSERT_TRUE(content.Runtime.Enqueue({ .Effect = effect, .Seed = 1, .Kind = ParticleInstanceKind::Placed,
                                          .Anchor = { .Entity = EntityId{ 3, 1 } } }));
    content.Runtime.Admit(content.Effects);
    const ParticleEffectHandle vent = content.Runtime.Started().front();

    const std::array<ParticleViewer, 2> awayThenFacing{ ParticleTestContent::ViewerOf(kAway),
                                                        ParticleTestContent::ViewerOf(kFacing) };
    const ParticleViewer farAway{ .View = awayThenFacing[1].View, .Position = Vec3d(0.0f, 0.0f, 400.0f) };
    const auto step = [&](std::span<const ParticleViewer> viewers) {
        content.Runtime.Admit(content.Effects);
        content.Runtime.Place(vent, ParticleTestContent::FrameAt(kVentAt), 0);
        content.Runtime.Advance(content.Effects, kFrame, { .Viewers = viewers });
    };

    step(std::span<const ParticleViewer>(awayThenFacing).first(1));
    EXPECT_EQ(ActivityOf(content, vent), ParticleActivity::Paused) << "the main camera alone looks away";
    step(awayThenFacing);
    EXPECT_EQ(ActivityOf(content, vent), ParticleActivity::Stepping) << "the second view sees it";
    EXPECT_EQ(content.Runtime.LastUpdate().EffectsFar, 0u);

    const std::array<ParticleViewer, 2> bothFar{ farAway, farAway };
    step(bothFar);
    EXPECT_EQ(content.Runtime.LastUpdate().EffectsFar, 1u) << "past its far distance from every view";
    const std::array<ParticleViewer, 2> oneNear{ farAway, awayThenFacing[1] };
    step(oneNear);
    EXPECT_EQ(content.Runtime.LastUpdate().EffectsFar, 0u) << "near one view is near enough";
}
