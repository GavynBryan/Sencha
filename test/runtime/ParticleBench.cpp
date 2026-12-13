// Records the particle runtime's costs, anchoring, simulation and extraction
// timed apart (scenarios in docs/particles/runtime.md, "Benchmarks"). Env-gated;
// scripts/bench_particles.sh runs it; a run that refused or dropped work fails.

#include "BenchRecorder.h"
#include "LinkedZonesFixture.h"
#include "ParticleTestContent.h"

#include <ecs/WorldComponentSchema.h>
#include <jobs/JobSystem.h>
#include <math/Mat.h>
#include <particles/ParticleAnchoring.h>
#include <particles/ParticleEmitterComponent.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsWorld.h>
#include <render/CameraProjection.h>
#include <render/extract/Camera.h>
#include <render/extract/ParticleExtraction.h>
#include <render/static_mesh/GpuStaticMesh.h>
#include <world/RuntimeComponentSchema.h>
#include <world/RuntimeWorld.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <limits>
#include <numbers>
#include <string>

namespace
{
Bench::Recorder Recorder;
constexpr double kFrame = 1.0 / 60.0;

int Frames() { return Bench::RepsFromEnvironment("SENCHA_PARTICLE_BENCH_FRAMES", 120); }

CameraRenderData WideCamera()
{
    CameraRenderData camera;
    camera.Position = Vec3d(0.0f, 0.0f, 400.0f);
    camera.View = Mat4::MakeLookAt(camera.Position, Vec3d::Zero(), Vec3d::Up());
    camera.Projection = MakeVulkanPerspective(std::numbers::pi_v<float> / 2.0f, 16.0f / 9.0f, 0.1f, 2000.0f);
    camera.ViewProjection = camera.Projection * camera.View;
    camera.ViewFrustum = Frustum::FromViewProjection(camera.ViewProjection);
    return camera;
}

std::string MovingEmitter(std::uint32_t alive, double lifetime, double rate)
{
    return std::format(R"({{ "max_particles": {}, "rate": {}, "duration": 1000, "lifetime": [{}, {}],
        "speed": [1, 3], "drag": 0.5, "gravity": 0.2, "size": [0.05, 0.2], "spin": [-90, 90],
        "size_over_life": [ {{ "at": 0, "value": 0.5 }}, {{ "at": 1, "value": 1.5 }} ],
        "opacity_over_life": [ {{ "at": 0, "value": 1 }}, {{ "at": 1, "value": 0 }} ] }})",
                       alive + alive / 8 + 8, rate, lifetime * 0.75, lifetime * 1.25);
}

struct Scenario
{
    std::string Name;
    std::uint32_t Particles = 0;
    std::uint32_t BlockSize = 0;
};

// Holds a run's measurements and fails it if any work was refused or dropped.
struct Measured
{
    std::vector<double> Simulate;
    std::vector<double> Admit;
    std::vector<double> Extract;
    std::uint64_t Live = 0;
    std::uint64_t HeldSlots = 0;
    std::uint32_t Refused = 0;
    std::uint32_t Dropped = 0;
    std::uint64_t Crossings = 0;
    std::size_t PoolBytes = 0;

    void Sample(ParticleTestContent& content, ParticleExtractor& extractor, ParticleRenderFrame& frame,
                const CameraRenderData& camera, const ParticleEnvironment& environment = {})
    {
        auto start = Bench::Clock::now();
        content.Runtime.Admit(content.Effects);
        const double admit = Bench::MillisecondsSince(start);
        content.Runtime.Advance(content.Effects, kFrame, environment);
        Simulate.push_back(Bench::MillisecondsSince(start));
        Admit.push_back(admit);
        start = Bench::Clock::now();
        extractor.Extract(content.Runtime, camera, nullptr, std::numeric_limits<std::uint32_t>::max(), frame);
        Extract.push_back(Bench::MillisecondsSince(start));
        const ParticleUpdateStats& update = content.Runtime.LastUpdate();
        Refused += update.RefusedParticles + update.RefusedEffects + update.RefusedRequests + update.Capped
                 + update.RefusedCrossings;
        Crossings += update.Crossings;
        Dropped += frame.ParticlesOverBudget + frame.EmittersCulled;
        Live += content.Runtime.LiveParticles();
        HeldSlots += static_cast<std::uint64_t>(content.Runtime.Blocks().HeldBlocks()) * content.Runtime.Blocks().BlockSize();
        PoolBytes = content.Runtime.Blocks().MemoryBytes();
    }

    void Record(const Scenario& scenario)
    {
        const std::string prefix =
            std::format("particles.{}.n_{}.block_{}", scenario.Name, scenario.Particles, scenario.BlockSize);
        EXPECT_EQ(Refused, 0u) << prefix << " refused work: a failed run, not a fast one";
        EXPECT_EQ(Dropped, 0u) << prefix << " dropped work: a failed run, not a fast one";
        const double frames = static_cast<double>(Simulate.size());
        Recorder.Record(prefix + ".simulate_ms", "ms", Bench::Median(Simulate));
        Recorder.Record(prefix + ".simulate_p95_ms", "ms", Bench::Percentile(Simulate, 0.95));
        Recorder.Record(prefix + ".admit_ms", "ms", Bench::Median(Admit));
        Recorder.Record(prefix + ".extract_ms", "ms", Bench::Median(Extract));
        Recorder.Record(prefix + ".live_mean", "count", static_cast<double>(Live) / frames);
        Recorder.Record(prefix + ".block_occupancy_pct", "pct",
                        HeldSlots > 0 ? 100.0 * static_cast<double>(Live) / static_cast<double>(HeldSlots) : 0.0);
        Recorder.Record(prefix + ".refused", "count", static_cast<double>(Refused + Dropped));
        if (Crossings > 0)
            Recorder.Record(prefix + ".crossings_per_frame", "count", static_cast<double>(Crossings) / frames);
        Recorder.Record(prefix + ".pool_bytes", "bytes", static_cast<double>(PoolBytes));
    }
};

// Every emitter holds whole blocks, so the pool a scenario needs grows with the
// block size when emitters are small: capacity is sized for the blocks the live
// emitters hold, which is what the occupancy metric then reports.
ParticleLimits LimitsFor(const Scenario& scenario, std::uint32_t effects, std::uint32_t emitters,
                         std::uint32_t mostPerEmitter)
{
    const std::uint32_t blocksPerEmitter = (mostPerEmitter + scenario.BlockSize - 1) / scenario.BlockSize;
    const std::uint32_t held = emitters * blocksPerEmitter * scenario.BlockSize;
    return { .Particles = std::max(scenario.Particles + scenario.Particles / 2, held + held / 8),
             .BlockSize = scenario.BlockSize,
             .Effects = effects,
             .SpawnRequests = effects };
}

// Eight emitters sharing the population: few, dense.
void MeasureDense(const Scenario& scenario)
{
    ParticleTestContent content(LimitsFor(scenario, 16, 8, scenario.Particles / 8 + scenario.Particles / 64 + 8));
    const double lifetime = 2.0;
    const std::uint32_t perEmitter = scenario.Particles / 8;
    std::string emitters;
    for (int emitter = 0; emitter < 8; ++emitter)
        emitters += (emitter == 0 ? "" : ",") + MovingEmitter(perEmitter, lifetime, perEmitter / lifetime);
    const DataAssetHandle asset = content.Add("asset://bench/dense.sdata", "{ \"emitters\": [" + emitters + "] }");
    (void)content.Emit(asset, Vec3d::Zero(), 1);
    for (int frame = 0; frame < 160; ++frame)
        content.Advance(kFrame);
    ParticleExtractor extractor;
    ParticleRenderFrame frame;
    const CameraRenderData camera = WideCamera();
    Measured measured;
    for (int sample = 0; sample < Frames(); ++sample)
        measured.Sample(content, extractor, frame, camera);
    measured.Record(scenario);
}

// One small emitter per effect, many effects: sparse.
void MeasureSparse(const Scenario& scenario)
{
    constexpr std::uint32_t kPerEffect = 50;
    const std::uint32_t effects = scenario.Particles / kPerEffect;
    ParticleTestContent content(LimitsFor(scenario, effects + 16, effects, kPerEffect + kPerEffect / 8 + 8));
    const DataAssetHandle asset = content.Add(
        "asset://bench/sparse.sdata", "{ \"emitters\": [" + MovingEmitter(kPerEffect, 2.0, kPerEffect / 2.0) + "] }");
    const std::uint32_t side = static_cast<std::uint32_t>(std::ceil(std::sqrt(static_cast<double>(effects))));
    for (std::uint32_t n = 0; n < effects; ++n)
        (void)content.Runtime.Enqueue({ .Effect = asset,
                                        .Point = Vec3d(static_cast<float>(n % side) * 3.0f - 1.5f * side,
                                                       static_cast<float>(n / side) * 3.0f - 1.5f * side, 0.0f),
                                        .Seed = n + 1 });
    for (int frame = 0; frame < 160; ++frame)
        content.Advance(kFrame);
    ParticleExtractor extractor;
    ParticleRenderFrame frame;
    const CameraRenderData camera = WideCamera();
    Measured measured;
    for (int sample = 0; sample < Frames(); ++sample)
        measured.Sample(content, extractor, frame, camera);
    measured.Record(scenario);
}

// Short bursts started every frame and retired as they finish.
void MeasureChurn(const Scenario& scenario)
{
    constexpr std::uint32_t kPerEffect = 20;
    constexpr int kLifeFrames = 15;
    const std::uint32_t perFrame = scenario.Particles / (kPerEffect * kLifeFrames);
    ParticleTestContent content(
        LimitsFor(scenario, perFrame * (kLifeFrames + 2), perFrame * (kLifeFrames + 2), kPerEffect));
    const DataAssetHandle asset = content.Add("asset://bench/spark.sdata", std::format(R"({{ "emitters": [ {{
        "max_particles": {0}, "bursts": [ {{ "count": {0} }} ], "lifetime": [0.24, 0.25], "speed": [2, 6],
        "shape": "cone", "angle": 50, "gravity": 1 }} ] }})", kPerEffect));
    std::uint64_t seed = 1;
    const auto spawn = [&] {
        for (std::uint32_t k = 0; k < perFrame; ++k, ++seed)
            (void)content.Runtime.Enqueue({ .Effect = asset,
                                            .Point = Vec3d(static_cast<float>(seed % 97) - 48.0f,
                                                           static_cast<float>(seed % 53) - 26.0f, 0.0f),
                                            .Seed = seed });
    };
    for (int frame = 0; frame < 60; ++frame)
    {
        spawn();
        content.Advance(kFrame);
    }
    ParticleExtractor extractor;
    ParticleRenderFrame frame;
    const CameraRenderData camera = WideCamera();
    Measured measured;
    for (int sample = 0; sample < Frames(); ++sample)
    {
        spawn();
        measured.Sample(content, extractor, frame, camera);
    }
    measured.Record(scenario);
    Recorder.Record(std::format("particles.churn.n_{}.block_{}.effects_started_per_frame", scenario.Particles,
                                scenario.BlockSize),
                    "count", perFrame);
}

// One burst holding the population, decaying over its varied lifetimes; blocks
// return to the pool as each emitter's tail empties.
void MeasureDecay(const Scenario& scenario)
{
    ParticleTestContent content(LimitsFor(scenario, 4, 8, scenario.Particles / 8));
    std::string emitters;
    for (int emitter = 0; emitter < 8; ++emitter)
        emitters += std::format(R"({0}{{ "max_particles": {1}, "bursts": [ {{ "count": {1} }} ], "lifetime": [0.2, 2.0],
            "speed": [1, 4], "shape": "sphere", "radius": 5 }})",
                                emitter == 0 ? "" : ",", scenario.Particles / 8);
    (void)content.Emit(content.Add("asset://bench/decay.sdata", "{ \"emitters\": [" + emitters + "] }"));
    const std::uint32_t peakBlocks = content.Runtime.Blocks().HeldBlocks();
    std::vector<double> simulate;
    std::uint32_t freedHalfway = 0;
    for (int frame = 0; content.Runtime.ActiveEffects() > 0 && frame < 600; ++frame)
    {
        const auto start = Bench::Clock::now();
        content.Advance(kFrame);
        simulate.push_back(Bench::MillisecondsSince(start));
        if (frame == 60)
            freedHalfway = peakBlocks - content.Runtime.Blocks().HeldBlocks();
        EXPECT_LT(content.Runtime.Blocks().HeldBlocks() * content.Runtime.Blocks().BlockSize(),
                  content.Runtime.LiveParticles() + 8 * content.Runtime.Blocks().BlockSize())
            << "an emitter holds no more than one partial block";
    }
    EXPECT_EQ(content.Runtime.Blocks().HeldBlocks(), 0u);
    const std::string prefix =
        std::format("particles.decay.n_{}.block_{}", scenario.Particles, scenario.BlockSize);
    Recorder.Record(prefix + ".simulate_ms", "ms", Bench::Median(simulate));
    Recorder.Record(prefix + ".blocks_peak", "count", peakBlocks);
    Recorder.Record(prefix + ".blocks_freed_by_1s_pct", "pct", 100.0 * freedHalfway / std::max(peakBlocks, 1u));
}

WorldComponentSchema EngineSchema()
{
    WorldComponentSchema schema;
    RegisterEngineRuntimeComponents(schema);
    schema.Seal();
    return schema;
}

// A partitioned World whose frames run the way ParticleSystem runs them:
// admit, anchor, advance; each part timed, and extraction after.
struct AnchoredBench
{
    explicit AnchoredBench(const ParticleLimits& limits)
        : Content(limits)
    {
        Content.Runtime.Settings.MaxStepSeconds = 0.1f;
    }

    EntityId Spawn(StoragePartitionId partition, Vec3d at)
    {
        const EntityId entity = Zones.Entities().CreateEntity(partition);
        Zones.Entities().AddComponent<LocalTransform>(entity,
                                                      LocalTransform{ Transform3f(at, Quatf::Identity(), Vec3d::One()) });
        return entity;
    }

    void Frame(bool sample)
    {
        Zones.FlushLifecycleRequests();
        (void)Zones.BeginResidencyProcessing();
        Zones.FinalizeResidencyProcessing();
        const FrameZoneView& view = Zones.BuildFrameView();
        auto start = Bench::Clock::now();
        Content.Runtime.Admit(Content.Effects);
        Anchoring.Place(Zones.Entities(), view.Visible, 1.0, Content.Runtime, Content.Effects);
        const double anchor = Bench::MillisecondsSince(start);
        start = Bench::Clock::now();
        const ParticleViewer viewer = ParticleTestContent::ViewerOf(Camera);
        Content.Runtime.Advance(Content.Effects, kFrame,
                                { .Viewers = Seen ? std::span<const ParticleViewer>(&viewer, 1) : std::span<const ParticleViewer>{},
                                  .Links = Links });
        const double simulate = Bench::MillisecondsSince(start);
        Zones.EndFrameView();
        start = Bench::Clock::now();
        Extractor.Extract(Content.Runtime, Camera, nullptr, std::numeric_limits<std::uint32_t>::max(), Drawn);
        const double extract = Bench::MillisecondsSince(start);
        const ParticleUpdateStats& update = Content.Runtime.LastUpdate();
        Refused += update.RefusedParticles + update.RefusedEffects + update.RefusedRequests + update.Capped
                 + update.UnresolvedEffects;
        Dropped += Drawn.ParticlesOverBudget + (Seen ? 0 : Drawn.EmittersCulled);
        if (!sample)
            return;
        Culled += Drawn.EmittersCulled;
        Paused += update.EffectsPaused;
        Far += update.EffectsFar;
        Anchor.push_back(anchor);
        Simulate.push_back(simulate);
        Extract.push_back(extract);
        Live += Content.Runtime.LiveParticles();
    }

    void Record(const std::string& prefix)
    {
        EXPECT_EQ(Refused, 0u) << prefix << " refused work: a failed run, not a fast one";
        EXPECT_EQ(Dropped, 0u) << prefix << " dropped work: a failed run, not a fast one";
        Recorder.Record(prefix + ".anchor_ms", "ms", Bench::Median(Anchor));
        Recorder.Record(prefix + ".simulate_ms", "ms", Bench::Median(Simulate));
        Recorder.Record(prefix + ".simulate_p95_ms", "ms", Bench::Percentile(Simulate, 0.95));
        Recorder.Record(prefix + ".extract_ms", "ms", Bench::Median(Extract));
        const double frames = static_cast<double>(Simulate.size());
        Recorder.Record(prefix + ".live_mean", "count", static_cast<double>(Live) / frames);
        Recorder.Record(prefix + ".refused", "count", static_cast<double>(Refused + Dropped));
        if (!Seen)
            return;
        Recorder.Record(prefix + ".emitters_culled_per_frame", "count", static_cast<double>(Culled) / frames);
        Recorder.Record(prefix + ".effects_paused_per_frame", "count", static_cast<double>(Paused) / frames);
        Recorder.Record(prefix + ".effects_far_per_frame", "count", static_cast<double>(Far) / frames);
    }

    WorldComponentSchema Schema = EngineSchema();
    RuntimeWorld Zones{ Schema };
    ParticleTestContent Content;
    ParticleAnchoring Anchoring;
    ParticleExtractor Extractor;
    ParticleRenderFrame Drawn;
    CameraRenderData Camera = WideCamera();
    // Seen from Camera, as ParticleSystem sees from the presented one: instances
    // may pause or emit their far rate, and culling is intended and reported.
    bool Seen = false;
    // The links every frame's step is given.
    std::span<const ResolvedLink> Links;
    std::vector<double> Anchor, Simulate, Extract;
    std::uint64_t Live = 0;
    std::uint64_t Culled = 0, Paused = 0, Far = 0;
    std::uint32_t Refused = 0;
    std::uint32_t Dropped = 0;
};

Vec3d CirclePoint(std::uint32_t index, std::uint32_t count, double seconds, float radius, float speed)
{
    const double angle = 2.0 * std::numbers::pi * index / count + speed * seconds / radius;
    const float ring = radius * (0.5f + 0.5f * static_cast<float>(index % 7) / 6.0f);
    return Vec3d(ring * static_cast<float>(std::cos(angle)), ring * static_cast<float>(std::sin(angle)), 0.0f);
}

// A link no particle comes near: what a world with one active link costs its instances far from it.
ResolvedLink FarLink()
{
    return linked_zones::MakeResolvedLink(LinkId{ 1 }, linked_zones::At(Vec3d(5000.0f, 1.0f, 0.0f)),
                                          linked_zones::At(Vec3d(5040.0f, 1.0f, 0.0f), 90.0f), Vec2d{ 3.0f, 3.0f });
}

// Held effects, one per entity, every entity moving each frame: the anchoring
// pass places them all and their world-space particles trail behind.
void MeasureAttached(std::uint32_t emitters, bool farLink)
{
    constexpr std::uint32_t kPerEmitter = 24;
    AnchoredBench bench({ .Particles = emitters * 64, .BlockSize = 32, .Effects = emitters + 16,
                          .SpawnRequests = emitters + 16 });
    const ResolvedLink far = FarLink();
    if (farLink)
        bench.Links = std::span<const ResolvedLink>(&far, 1);
    const DataAssetHandle effect = bench.Content.Add("asset://bench/attached.sdata", std::format(R"({{ "emitters": [ {{
        "max_particles": {}, "rate": {}, "inherit_velocity": 0.3, "lifetime": [0.9, 1.1], "speed": [0.5, 1],
        "size": [0.05, 0.1], "drag": 1 }} ] }})", kPerEmitter * 2, kPerEmitter));
    const StoragePartitionId partition = bench.Zones.AttachZone(ZoneId{ 1 }, { .Visible = true, .Logic = true }).Partition;
    std::vector<EntityId> bodies;
    for (std::uint32_t n = 0; n < emitters; ++n)
    {
        bodies.push_back(bench.Spawn(partition, CirclePoint(n, emitters, 0.0, 200.0f, 8.0f)));
        (void)bench.Content.Runtime.Enqueue({ .Effect = effect, .Seed = n + 1, .Kind = ParticleInstanceKind::Held,
                                              .Holder = { .Entity = bodies.back(), .Key = 1 },
                                              .Anchor = { .Entity = bodies.back() } });
    }
    double seconds = 0.0;
    const auto move = [&] {
        seconds += kFrame;
        for (std::uint32_t n = 0; n < emitters; ++n)
            bench.Zones.Entities().TryGet<LocalTransform>(bodies[n])->Value.Position =
                CirclePoint(n, emitters, seconds, 200.0f, 8.0f);
    };
    for (int frame = 0; frame < 90; ++frame)
    {
        move();
        bench.Frame(false);
    }
    for (int sample = 0; sample < Frames(); ++sample)
    {
        move();
        bench.Frame(true);
    }
    bench.Record(std::format("particles.attached.emitters_{}{}", emitters, farLink ? ".far_link" : ""));
}

// Few emitters moving fast, spawning by the metre along their path.
void MeasureDistance(std::uint32_t emitters, float speed)
{
    constexpr float kPerMetre = 1.0f;
    constexpr double kLifetime = 0.5;
    const auto alive = static_cast<std::uint32_t>(speed * kPerMetre * kLifetime * 1.3) + 16;
    AnchoredBench bench({ .Particles = emitters * (alive + 64), .BlockSize = 32, .Effects = emitters + 16,
                          .SpawnRequests = emitters + 16 });
    const DataAssetHandle effect = bench.Content.Add("asset://bench/streak.sdata", std::format(R"({{ "emitters": [ {{
        "max_particles": {}, "per_metre": {}, "lifetime": [{}, {}], "size": [0.1, 0.2],
        "size_over_life": [ {{ "at": 0, "value": 1 }}, {{ "at": 1, "value": 0 }} ] }} ] }})",
                                                                         alive, kPerMetre, kLifetime * 0.9, kLifetime));
    const StoragePartitionId partition = bench.Zones.AttachZone(ZoneId{ 1 }, { .Visible = true, .Logic = true }).Partition;
    std::vector<EntityId> bolts;
    for (std::uint32_t n = 0; n < emitters; ++n)
    {
        bolts.push_back(bench.Spawn(partition, CirclePoint(n, emitters, 0.0, 250.0f, speed)));
        bench.Zones.Entities().AddComponent<ParticleEmitterComponent>(
            bolts.back(), ParticleEmitterComponent{ .Effect = effect, .Seed = n + 1 });
    }
    double seconds = 0.0;
    const auto move = [&] {
        seconds += kFrame;
        for (std::uint32_t n = 0; n < emitters; ++n)
            bench.Zones.Entities().TryGet<LocalTransform>(bolts[n])->Value.Position =
                CirclePoint(n, emitters, seconds, 250.0f, speed);
    };
    for (int frame = 0; frame < 60; ++frame)
    {
        move();
        bench.Frame(false);
    }
    for (int sample = 0; sample < Frames(); ++sample)
    {
        move();
        bench.Frame(true);
    }
    bench.Record(std::format("particles.distance.emitters_{}.speed_{}", emitters, static_cast<int>(speed)));
}

// A zone holding many placed emitters unloads while drawn: the frame that ends
// them all, and the frames until their particles have gone, against the frames
// before it.
void MeasureZoneDetach(std::uint32_t emitters, ParticleEndPolicy policy)
{
    AnchoredBench bench({ .Particles = emitters * 64, .BlockSize = 32, .Effects = emitters + 16,
                          .SpawnRequests = emitters + 16 });
    const DataAssetHandle effect = bench.Content.Add("asset://bench/vent.sdata", R"({ "emitters": [ {
        "max_particles": 48, "rate": 30, "lifetime": [0.8, 1.2], "speed": [1, 2], "shape": "cone", "angle": 20,
        "size": [0.1, 0.3] } ] })");
    const ZoneId zone{ 1 };
    const StoragePartitionId partition = bench.Zones.AttachZone(zone, { .Visible = true, .Logic = true }).Partition;
    const std::uint32_t side = static_cast<std::uint32_t>(std::ceil(std::sqrt(static_cast<double>(emitters))));
    for (std::uint32_t n = 0; n < emitters; ++n)
    {
        const EntityId vent = bench.Spawn(partition, Vec3d(static_cast<float>(n % side) * 4.0f - 2.0f * side,
                                                           static_cast<float>(n / side) * 4.0f - 2.0f * side, 0.0f));
        bench.Zones.Entities().AddComponent<ParticleEmitterComponent>(
            vent, ParticleEmitterComponent{ .Effect = effect, .WhenDestroyed = policy, .Seed = n + 1 });
    }
    for (int frame = 0; frame < 90; ++frame)
        bench.Frame(false);
    for (int sample = 0; sample < Frames(); ++sample)
        bench.Frame(true);
    const std::string prefix = std::format("particles.zone_detach.emitters_{}.{}", emitters,
                                           policy == ParticleEndPolicy::Destroy ? "destroy" : "expire");
    bench.Record(prefix + ".steady");
    const std::uint32_t heldBefore = bench.Content.Runtime.Blocks().HeldBlocks();

    bench.Zones.RequestDetach(zone);
    bench.Anchor.clear();
    bench.Simulate.clear();
    bench.Extract.clear();
    bench.Frame(true);
    EXPECT_EQ(bench.Content.Runtime.LastUpdate().EffectsEnded, emitters) << prefix;
    Recorder.Record(prefix + ".detach_frame.anchor_ms", "ms", bench.Anchor.back());
    Recorder.Record(prefix + ".detach_frame.simulate_ms", "ms", bench.Simulate.back());
    Recorder.Record(prefix + ".detach_frame.blocks_freed_pct", "pct",
                    100.0 * (heldBefore - bench.Content.Runtime.Blocks().HeldBlocks()) / std::max(heldBefore, 1u));
    int frames = 1;
    while (bench.Content.Runtime.ActiveEffects() > 0 && frames < 600)
    {
        bench.Frame(true);
        ++frames;
    }
    EXPECT_EQ(bench.Content.Runtime.Blocks().HeldBlocks(), 0u) << prefix;
    Recorder.Record(prefix + ".frames_to_reclaim", "count", frames);
    Recorder.Record(prefix + ".reclaim.simulate_ms", "ms", Bench::Median(bench.Simulate));
}
// A floor and a grid of pillars: what colliding particles strike.
struct LevelGeometry
{
    PhysicsWorld Physics;
    PhysicsQueries Queries{ Physics };

    LevelGeometry()
    {
        Add(Vec3d(0.0f, -0.5f, 0.0f), Vec3d(200.0f, 0.5f, 200.0f));
        for (int x = -4; x <= 4; ++x)
            for (int z = -4; z <= 4; ++z)
                Add(Vec3d(x * 10.0f + 2.5f, 2.0f, z * 10.0f + 2.5f), Vec3d(0.5f, 2.0f, 0.5f));
    }

    void Add(Vec3d centre, Vec3d half)
    {
        BodyDesc box;
        box.Shape = CollisionShape::MakeBox(half);
        box.Position = centre;
        box.Layer = CollisionLayer::Static;
        (void)Physics.AddBody(box);
    }
};

// Frames of effects started at points, timed as ParticleSystem runs them:
// admit, advance (its colliding emitters' share reported apart), extract.
struct CollisionBench
{
    explicit CollisionBench(const ParticleLimits& limits)
        : Content(limits)
    {
        Content.Runtime.Settings.MaxStepSeconds = 0.1f;
    }

    void Frame(bool sample, const ParticleEnvironment& environment)
    {
        auto start = Bench::Clock::now();
        Content.Runtime.Admit(Content.Effects);
        const double admit = Bench::MillisecondsSince(start);
        start = Bench::Clock::now();
        Content.Runtime.Advance(Content.Effects, kFrame, environment);
        const double simulate = Bench::MillisecondsSince(start);
        start = Bench::Clock::now();
        Extractor.Extract(Content.Runtime, Camera, nullptr, std::numeric_limits<std::uint32_t>::max(), Drawn);
        const double extract = Bench::MillisecondsSince(start);
        const ParticleUpdateStats& update = Content.Runtime.LastUpdate();
        Unintended += update.RefusedParticles + update.RefusedEffects + update.RefusedRequests + update.Capped
                    + update.UnresolvedEffects + Drawn.ParticlesOverBudget + Drawn.EmittersCulled;
        if (!sample)
            return;
        Anchor.push_back(admit);
        Simulate.push_back(simulate);
        Collide.push_back(update.CollideMilliseconds);
        Extract.push_back(extract);
        Live += Content.Runtime.LiveParticles();
        Rays += update.RaysCast;
        RaysRefused += update.RaysRefused;
        Destroyed += update.DestroyedOutOfRays;
        Collisions += update.Collisions;
        ContactEffects += update.ContactEffects;
        ContactEffectsRefused += update.RefusedContactEffects;
    }

    void Record(const std::string& prefix)
    {
        EXPECT_EQ(Unintended, 0u) << prefix << " dropped work it did not mean to: a failed run, not a fast one";
        const double frames = static_cast<double>(Simulate.size());
        Recorder.Record(prefix + ".anchor_ms", "ms", Bench::Median(Anchor));
        Recorder.Record(prefix + ".simulate_ms", "ms", Bench::Median(Simulate));
        Recorder.Record(prefix + ".simulate_p95_ms", "ms", Bench::Percentile(Simulate, 0.95));
        Recorder.Record(prefix + ".collide_ms", "ms", Bench::Median(Collide));
        Recorder.Record(prefix + ".extract_ms", "ms", Bench::Median(Extract));
        Recorder.Record(prefix + ".live_mean", "count", static_cast<double>(Live) / frames);
        Recorder.Record(prefix + ".rays_per_frame", "count", static_cast<double>(Rays) / frames);
        Recorder.Record(prefix + ".rays_refused_per_frame", "count", static_cast<double>(RaysRefused) / frames);
        Recorder.Record(prefix + ".destroyed_out_of_rays_per_frame", "count", static_cast<double>(Destroyed) / frames);
        Recorder.Record(prefix + ".collisions_per_frame", "count", static_cast<double>(Collisions) / frames);
        Recorder.Record(prefix + ".contact_effects_per_frame", "count", static_cast<double>(ContactEffects) / frames);
        Recorder.Record(prefix + ".contact_effects_refused_per_frame", "count",
                        static_cast<double>(ContactEffectsRefused) / frames);
        Recorder.Record(prefix + ".refused", "count", static_cast<double>(Unintended));
    }

    ParticleTestContent Content;
    ParticleExtractor Extractor;
    ParticleRenderFrame Drawn;
    CameraRenderData Camera = WideCamera();
    std::vector<double> Anchor, Simulate, Collide, Extract;
    std::uint64_t Live = 0, Rays = 0, RaysRefused = 0, Destroyed = 0, Collisions = 0, ContactEffects = 0,
                  ContactEffectsRefused = 0;
    std::uint32_t Unintended = 0;
};

std::string BouncingEmitter(std::uint32_t alive, std::string_view collision)
{
    constexpr double kLifetime = 2.0;
    return std::format(R"({{ "max_particles": {}, "rate": {}, "duration": 1000, "lifetime": [{}, {}], "shape": "cone",
        "angle": 40, "speed": [4, 8], "gravity": 1, "size": [0.05, 0.1] {}{} }})",
                       alive + alive / 4 + 8, alive / kLifetime, kLifetime * 0.8, kLifetime * 1.2,
                       collision.empty() ? "" : ", ", collision);
}

// Effects spread over the level, each a fountain of bouncing particles; the
// same population with and without collision, and over budget each way.
void MeasureCollision(std::string_view name, std::uint32_t particles, std::string_view collision,
                      std::uint32_t rayBudget)
{
    constexpr std::uint32_t kPerEffect = 100;
    const std::uint32_t effects = particles / kPerEffect;
    LevelGeometry level;
    CollisionBench bench({ .Particles = particles * 2 + effects * 64, .BlockSize = 32, .Effects = effects + 16,
                           .SpawnRequests = effects + 16 });
    bench.Content.Runtime.Settings.MaxCollisionRays = rayBudget;
    const DataAssetHandle effect = bench.Content.Add(
        "asset://bench/fountain.sdata", "{ \"emitters\": [" + BouncingEmitter(kPerEffect, collision) + "] }");
    const std::uint32_t side = static_cast<std::uint32_t>(std::ceil(std::sqrt(static_cast<double>(effects))));
    for (std::uint32_t n = 0; n < effects; ++n)
        (void)bench.Content.Runtime.Enqueue(
            { .Effect = effect,
              .Point = Vec3d(static_cast<float>(n % side) * 4.0f - 2.0f * side, 0.5f,
                             static_cast<float>(n / side) * 4.0f - 2.0f * side),
              .Seed = n + 1 });
    const ParticleEnvironment environment{ .Collision = &level.Queries };
    for (int frame = 0; frame < 180; ++frame)
        bench.Frame(false, environment);
    for (int sample = 0; sample < Frames(); ++sample)
        bench.Frame(true, environment);
    bench.Record(std::format("particles.collision.{}.n_{}", name, particles));
}

// Sprays whose every contact asks for a contact effect, far more than a frame admits.
void MeasureContactStorm(std::uint32_t sprays)
{
    LevelGeometry level;
    CollisionBench bench({ .Particles = sprays * 256 + 32768, .BlockSize = 32, .Effects = sprays + 2048,
                           .SpawnRequests = 256 });
    // Every contact swept, so the contact effect limit is what refuses.
    bench.Content.Runtime.Settings.MaxCollisionRays = 1u << 20;
    (void)bench.Content.Add("asset://bench/splash.sdata", R"({ "emitters": [ { "max_particles": 8,
        "bursts": [ { "count": 6 } ], "lifetime": [0.25, 0.4], "shape": "cone", "angle": 55, "speed": [1, 2],
        "gravity": 1, "size": [0.03, 0.05] } ] })");
    const DataAssetHandle spray = bench.Content.Add("asset://bench/spray.sdata", R"({ "emitters": [ {
        "max_particles": 200, "rate": 100, "duration": 1000, "lifetime": [1.2, 1.6], "shape": "cone", "angle": 15,
        "speed": [6, 8], "gravity": 1, "size": [0.05, 0.08], "collides": true, "on_contact": "destroy",
        "contact_effect": "asset://bench/splash.sdata" } ] })");
    for (std::uint32_t n = 0; n < sprays; ++n)
        (void)bench.Content.Runtime.Enqueue(
            { .Effect = spray, .Point = Vec3d(static_cast<float>(n % 20) * 3.0f - 30.0f, 1.0f,
                                              static_cast<float>(n / 20) * 3.0f - 30.0f),
              .Normal = Vec3d(0.6f, 0.8f, 0.0f), .Seed = n + 1 });
    const ParticleEnvironment environment{ .Collision = &level.Queries };
    for (int frame = 0; frame < 180; ++frame)
        bench.Frame(false, environment);
    for (int sample = 0; sample < Frames(); ++sample)
        bench.Frame(true, environment);
    bench.Record(std::format("particles.contact_storm.sprays_{}", sprays));
}

// The dense population with turbulence and without: what wandering adds per particle.
void MeasureTurbulence(std::uint32_t particles, bool turbulent)
{
    const Scenario scenario{ turbulent ? "turbulent" : "calm", particles, 32 };
    ParticleTestContent content(LimitsFor(scenario, 16, 8, particles / 8 + particles / 64 + 8));
    const std::uint32_t perEmitter = particles / 8;
    std::string emitter = MovingEmitter(perEmitter, 2.0, perEmitter / 2.0);
    if (turbulent)
        emitter.insert(emitter.rfind('}'), R"(, "turbulence": 0.4, "turbulence_frequency": 2)");
    std::string emitters;
    for (int index = 0; index < 8; ++index)
        emitters += (index == 0 ? "" : ",") + emitter;
    (void)content.Emit(content.Add("asset://bench/air.sdata", "{ \"emitters\": [" + emitters + "] }"), Vec3d::Zero(), 1);
    for (int frame = 0; frame < 160; ++frame)
        content.Advance(kFrame);
    ParticleExtractor extractor;
    ParticleRenderFrame frame;
    Measured measured;
    for (int sample = 0; sample < Frames(); ++sample)
        measured.Sample(content, extractor, frame, WideCamera());
    measured.Record(scenario);
}

// Spawning in isolation: bursts of particles each frame into one emitter, with
// the emitter still and moving, so the per-spawn cost can be read apart.
void MeasureSpawnCost(bool moving)
{
    constexpr std::uint32_t kPerFrame = 1500;
    ParticleTestContent content({ .Particles = kPerFrame * 12, .BlockSize = 32, .Effects = 4, .SpawnRequests = 4 });
    content.Runtime.Settings.MaxStepSeconds = 0.1f;
    const DataAssetHandle effect = content.Add("asset://bench/spawn.sdata", std::format(R"({{ "emitters": [ {{
        "max_particles": {}, "rate": {}, "lifetime": [0.1, 0.1], "speed": [1, 2] }} ] }})",
                                                                               kMaxParticlesPerEmitter, kPerFrame * 60));
    const ParticleEffectHandle held = content.Hold(effect, Vec3d::Zero(), 1);
    std::vector<double> step;
    double seconds = 0.0;
    std::uint64_t spawned = 0;
    for (int frame = 0; frame < 60 + Frames(); ++frame)
    {
        seconds += kFrame;
        const Vec3d at = moving ? Vec3d(static_cast<float>(seconds) * 10.0f, 0.0f, 0.0f) : Vec3d::Zero();
        const auto start = Bench::Clock::now();
        content.Follow(held, at, kFrame);
        if (frame < 60)
            continue;
        step.push_back(Bench::MillisecondsSince(start));
        spawned += content.Runtime.LastUpdate().Spawned;
        EXPECT_EQ(content.Runtime.LastUpdate().RefusedParticles + content.Runtime.LastUpdate().Capped, 0u)
            << "a spawn cost run that refused is a failed run";
    }
    const std::string prefix = std::format("particles.spawn_cost.{}", moving ? "moving" : "still");
    Recorder.Record(prefix + ".step_ms", "ms", Bench::Median(step));
    Recorder.Record(prefix + ".spawned_per_frame", "count", static_cast<double>(spawned) / static_cast<double>(step.size()));
    Recorder.Record(prefix + ".ns_per_spawn", "ns",
                    Bench::Median(step) * 1.0e6 / (static_cast<double>(spawned) / static_cast<double>(step.size())));
}
// The dense population drawn with each facing: what a facing adds to extraction.
// Spin is left out of every run, since a quad facing its velocity or standing
// upright cannot turn, so the four differ only in the quad they write.
void MeasureFacing(std::uint32_t particles, std::string_view facing)
{
    const Scenario scenario{ std::format("facing_{}", facing), particles, 32 };
    ParticleTestContent content(LimitsFor(scenario, 16, 8, particles / 8 + particles / 64 + 8));
    const std::uint32_t perEmitter = particles / 8;
    std::string emitter = MovingEmitter(perEmitter, 2.0, perEmitter / 2.0);
    emitter.erase(emitter.find(R"("spin": [-90, 90],)"), std::string_view(R"("spin": [-90, 90],)").size());
    emitter.insert(emitter.rfind('}'), std::format(R"(, "facing": "{}")", facing));
    std::string emitters;
    for (int index = 0; index < 8; ++index)
        emitters += (index == 0 ? "" : ",") + emitter;
    (void)content.Emit(content.Add("asset://bench/facing.sdata", "{ \"emitters\": [" + emitters + "] }"), Vec3d::Zero(), 1);
    for (int frame = 0; frame < 160; ++frame)
        content.Advance(kFrame);
    ParticleExtractor extractor;
    ParticleRenderFrame frame;
    Measured measured;
    for (int sample = 0; sample < Frames(); ++sample)
        measured.Sample(content, extractor, frame, WideCamera());
    measured.Record(scenario);
}

// The sparse population, every emitter in view, then seen from just above one
// corner so most are culled: what culling saves extraction. Culling here is
// intended and reported apart.
void MeasureCulling(std::uint32_t particles, bool mostlyOffScreen)
{
    constexpr std::uint32_t kPerEffect = 50;
    const std::uint32_t effects = particles / kPerEffect;
    const Scenario scenario{ mostlyOffScreen ? "culling_mostly_off_screen" : "culling_all_on_screen", particles, 32 };
    ParticleTestContent content(LimitsFor(scenario, effects + 16, effects, kPerEffect + kPerEffect / 8 + 8));
    const DataAssetHandle asset = content.Add(
        "asset://bench/sparse.sdata", "{ \"emitters\": [" + MovingEmitter(kPerEffect, 2.0, kPerEffect / 2.0) + "] }");
    const std::uint32_t side = static_cast<std::uint32_t>(std::ceil(std::sqrt(static_cast<double>(effects))));
    const float corner = -1.5f * static_cast<float>(side);
    for (std::uint32_t n = 0; n < effects; ++n)
        (void)content.Runtime.Enqueue({ .Effect = asset,
                                        .Point = Vec3d(static_cast<float>(n % side) * 3.0f + corner,
                                                       static_cast<float>(n / side) * 3.0f + corner, 0.0f),
                                        .Seed = n + 1 });
    for (int frame = 0; frame < 160; ++frame)
        content.Advance(kFrame);
    // Low enough over a point a quarter in that it sees about a tenth of the grid.
    const float extent = 3.0f * static_cast<float>(side);
    const Vec3d above(corner + 0.25f * extent, corner + 0.25f * extent, 0.12f * extent);
    const CameraRenderData camera = mostlyOffScreen
                                      ? ParticleTestContent::CameraLooking(above, above - Vec3d(0.0f, 0.0f, 1.0f), 16.0f / 9.0f)
                                      : WideCamera();
    ParticleExtractor extractor;
    ParticleRenderFrame frame;
    std::vector<double> extract;
    std::uint64_t culled = 0, visible = 0;
    for (int sample = 0; sample < Frames(); ++sample)
    {
        content.Advance(kFrame);
        const auto start = Bench::Clock::now();
        extractor.Extract(content.Runtime, camera, nullptr, std::numeric_limits<std::uint32_t>::max(), frame);
        extract.push_back(Bench::MillisecondsSince(start));
        culled += frame.EmittersCulled;
        visible += frame.ParticlesVisible;
        EXPECT_EQ(frame.ParticlesOverBudget, 0u);
        EXPECT_EQ(content.Runtime.LastUpdate().RefusedParticles + content.Runtime.LastUpdate().Capped, 0u)
            << scenario.Name << " refused work: a failed run, not a fast one";
    }
    const double frames = static_cast<double>(extract.size());
    const std::string prefix = std::format("particles.{}.n_{}", scenario.Name, particles);
    Recorder.Record(prefix + ".extract_ms", "ms", Bench::Median(extract));
    Recorder.Record(prefix + ".emitters", "count", effects);
    Recorder.Record(prefix + ".emitters_culled_per_frame", "count", static_cast<double>(culled) / frames);
    Recorder.Record(prefix + ".particles_visible_per_frame", "count", static_cast<double>(visible) / frames);
    Recorder.Record(prefix + ".live_mean", "count", static_cast<double>(content.Runtime.LiveParticles()));
}

// Placed vents over a level, seen as ParticleSystem sees them: all in view,
// then from just above one corner with the vents simulating and pausing, then
// all in view but past a far distance: what pausing and far emission save.
void MeasureDetail(std::uint32_t emitters, std::string_view name, std::string_view detail, bool mostlyOffScreen,
                   float distance, bool farLink = false)
{
    AnchoredBench bench({ .Particles = emitters * 64, .BlockSize = 32, .Effects = emitters + 16,
                          .SpawnRequests = emitters + 16 });
    bench.Seen = true;
    const ResolvedLink far = FarLink();
    if (farLink)
        bench.Links = std::span<const ResolvedLink>(&far, 1);
    const DataAssetHandle effect = bench.Content.Add("asset://bench/vent.sdata", std::format(R"({{ "emitters": [ {{
        "max_particles": 48, "rate": 30, "lifetime": [0.8, 1.2], "speed": [1, 2], "shape": "cone", "angle": 20,
        "size": [0.1, 0.3] }} ]{}{} }})", detail.empty() ? "" : ", ", detail));
    const StoragePartitionId partition = bench.Zones.AttachZone(ZoneId{ 1 }, { .Visible = true, .Logic = true }).Partition;
    const std::uint32_t side = static_cast<std::uint32_t>(std::ceil(std::sqrt(static_cast<double>(emitters))));
    const float corner = -2.0f * static_cast<float>(side);
    for (std::uint32_t n = 0; n < emitters; ++n)
    {
        const EntityId vent = bench.Spawn(partition, Vec3d(static_cast<float>(n % side) * 4.0f + corner,
                                                           static_cast<float>(n / side) * 4.0f + corner, 0.0f));
        bench.Zones.Entities().AddComponent<ParticleEmitterComponent>(
            vent, ParticleEmitterComponent{ .Effect = effect, .Seed = n + 1 });
    }
    // Every vent is seen while the population builds, so the measured frames
    // hold the same particles whichever way the camera then turns.
    bench.Camera = ParticleTestContent::CameraLooking(Vec3d(0.0f, 0.0f, distance), Vec3d::Zero(), 16.0f / 9.0f);
    for (int frame = 0; frame < 90; ++frame)
        bench.Frame(false);
    const float extent = 4.0f * static_cast<float>(side);
    const Vec3d above(corner + 0.25f * extent, corner + 0.25f * extent, 0.12f * extent);
    if (mostlyOffScreen)
        bench.Camera = ParticleTestContent::CameraLooking(above, above - Vec3d(0.0f, 0.0f, 1.0f), 16.0f / 9.0f);
    for (int sample = 0; sample < Frames(); ++sample)
        bench.Frame(true);
    bench.Record(std::format("particles.detail.{}.emitters_{}", name, emitters));
}

// The dense population, spin left out, drawn as quads and as ribbons: what a
// ribbon adds to simulation (keeping its particles in spawn order as they
// expire) and to extraction (a joint's direction and its head).
void MeasureRibbon(std::uint32_t particles, std::string_view render)
{
    const Scenario scenario{ std::format("ribbon_as_{}", render), particles, 32 };
    ParticleTestContent content(LimitsFor(scenario, 16, 8, particles / 8 + particles / 64 + 8));
    const std::uint32_t perEmitter = particles / 8;
    std::string emitter = MovingEmitter(perEmitter, 2.0, perEmitter / 2.0);
    emitter.erase(emitter.find(R"("spin": [-90, 90],)"), std::string_view(R"("spin": [-90, 90],)").size());
    emitter.insert(emitter.rfind('}'), std::format(R"(, "render": "{}")", render));
    std::string emitters;
    for (int index = 0; index < 8; ++index)
        emitters += (index == 0 ? "" : ",") + emitter;
    (void)content.Emit(content.Add("asset://bench/ribbon.sdata", "{ \"emitters\": [" + emitters + "] }"), Vec3d::Zero(), 1);
    for (int frame = 0; frame < 160; ++frame)
        content.Advance(kFrame);
    ParticleExtractor extractor;
    ParticleRenderFrame frame;
    Measured measured;
    for (int sample = 0; sample < Frames(); ++sample)
        measured.Sample(content, extractor, frame, WideCamera());
    measured.Record(scenario);
}

// Mesh particles tumbling or facing their velocity, every one in view, drawn
// from one mesh: simulation, and extraction into instances and draw runs.
void MeasureMesh(std::uint32_t particles, std::string_view orient)
{
    const Scenario scenario{ std::format("mesh_{}", orient), particles, 32 };
    ParticleTestContent content(LimitsFor(scenario, 16, 8, particles / 8 + particles / 64 + 8));
    const std::uint32_t perEmitter = particles / 8;
    std::string emitter = MovingEmitter(perEmitter, 2.0, perEmitter / 2.0);
    // Opaque: the fade out becomes a constant 1.
    emitter.replace(emitter.find(R"({ "at": 1, "value": 0 })"), std::string_view(R"({ "at": 1, "value": 0 })").size(),
                    R"({ "at": 1, "value": 1 })");
    emitter.insert(emitter.rfind('}'), std::format(R"(, "render": "mesh", "mesh": "asset://bench/chunk.smesh",
        "orient": "{}")", orient));
    std::string emitters;
    for (int index = 0; index < 8; ++index)
        emitters += (index == 0 ? "" : ",") + emitter;
    (void)content.Emit(content.Add("asset://bench/meshes.sdata", "{ \"emitters\": [" + emitters + "] }"), Vec3d::Zero(), 1);
    for (int frame = 0; frame < 160; ++frame)
        content.Advance(kFrame);
    GpuStaticMesh chunk;
    chunk.VertexBuffer = BufferHandle{ 1, 1 };
    chunk.IndexBuffer = BufferHandle{ 2, 1 };
    chunk.IndexCount = 36;
    chunk.LocalBounds = Aabb3d(Vec3d(-0.5f, -0.5f, -0.5f), Vec3d(0.5f, 0.5f, 0.5f));
    const ParticleMeshSource meshes{ .Find = [](std::string_view) { return StaticMeshHandle{ 1, 1 }; },
                                     .Get = [&](StaticMeshHandle) { return &chunk; },
                                     .Budget = std::numeric_limits<std::uint32_t>::max() };
    ParticleExtractor extractor;
    ParticleRenderFrame frame;
    std::vector<double> simulate, extract;
    std::uint32_t refused = 0;
    std::uint64_t drawn = 0, runs = 0;
    for (int sample = 0; sample < Frames(); ++sample)
    {
        auto start = Bench::Clock::now();
        content.Advance(kFrame);
        simulate.push_back(Bench::MillisecondsSince(start));
        start = Bench::Clock::now();
        extractor.Extract(content.Runtime, WideCamera(), nullptr, std::numeric_limits<std::uint32_t>::max(), frame, meshes);
        extract.push_back(Bench::MillisecondsSince(start));
        const ParticleUpdateStats& update = content.Runtime.LastUpdate();
        refused += update.RefusedParticles + update.Capped + frame.MeshParticlesOverBudget + frame.MeshParticlesUnresolved
                 + frame.EmittersCulled;
        drawn += frame.MeshInstances.size();
        runs += frame.MeshDraws.size();
    }
    const std::string prefix = std::format("particles.{}.n_{}", scenario.Name, particles);
    EXPECT_EQ(refused, 0u) << prefix << " refused or dropped work: a failed run, not a fast one";
    const double frames = static_cast<double>(simulate.size());
    Recorder.Record(prefix + ".simulate_ms", "ms", Bench::Median(simulate));
    Recorder.Record(prefix + ".extract_ms", "ms", Bench::Median(extract));
    Recorder.Record(prefix + ".instances_mean", "count", static_cast<double>(drawn) / frames);
    Recorder.Record(prefix + ".draws_mean", "count", static_cast<double>(runs) / frames);
    Recorder.Record(prefix + ".refused", "count", static_cast<double>(refused));
}

// Each way extraction writes the dense population, serially and across 3, 7 and 11
// workers (docs/renderer/particles.md, "Extraction across workers").
void MeasureWorkers(std::uint32_t particles, std::string_view variant)
{
    const Scenario scenario{ std::format("workers_{}", variant), particles, 32 };
    const bool sparse = variant == "sparse_budget";
    const std::uint32_t effects = sparse ? particles / 50 : 1;
    ParticleTestContent content(sparse ? LimitsFor(scenario, effects + 16, effects, 50 + 50 / 8 + 8)
                                       : LimitsFor(scenario, 16, 8, particles / 8 + particles / 64 + 8));
    std::string emitter = MovingEmitter(sparse ? 50 : particles / 8, 2.0, (sparse ? 50 : particles / 8) / 2.0);
    if (variant == "velocity")
    {
        emitter.erase(emitter.find(R"("spin": [-90, 90],)"), std::string_view(R"("spin": [-90, 90],)").size());
        emitter.insert(emitter.rfind('}'), R"(, "facing": "velocity")");
    }
    else if (variant == "sorted")
        emitter.insert(emitter.rfind('}'), R"(, "sort": true)");
    else if (variant == "ribbon")
    {
        emitter.erase(emitter.find(R"("spin": [-90, 90],)"), std::string_view(R"("spin": [-90, 90],)").size());
        emitter.insert(emitter.rfind('}'), R"(, "render": "ribbon")");
    }
    else if (variant == "mesh")
    {
        emitter.replace(emitter.find(R"({ "at": 1, "value": 0 })"), std::string_view(R"({ "at": 1, "value": 0 })").size(),
                        R"({ "at": 1, "value": 1 })");
        emitter.insert(emitter.rfind('}'), R"(, "render": "mesh", "mesh": "asset://bench/chunk.smesh")");
    }
    if (sparse)
    {
        const DataAssetHandle asset = content.Add("asset://bench/sparse.sdata", "{ \"emitters\": [" + emitter + "] }");
        const std::uint32_t side = static_cast<std::uint32_t>(std::ceil(std::sqrt(static_cast<double>(effects))));
        for (std::uint32_t n = 0; n < effects; ++n)
            (void)content.Runtime.Enqueue({ .Effect = asset,
                                            .Point = Vec3d(static_cast<float>(n % side) * 3.0f - 1.5f * side,
                                                           static_cast<float>(n / side) * 3.0f - 1.5f * side, 0.0f),
                                            .Seed = n + 1 });
    }
    else
    {
        std::string emitters;
        for (int index = 0; index < 8; ++index)
            emitters += (index == 0 ? "" : ",") + emitter;
        (void)content.Emit(content.Add("asset://bench/workers.sdata", "{ \"emitters\": [" + emitters + "] }"),
                           Vec3d::Zero(), 1);
    }
    for (int frame = 0; frame < 160; ++frame)
        content.Advance(kFrame);
    GpuStaticMesh chunk;
    chunk.VertexBuffer = BufferHandle{ 1, 1 };
    chunk.IndexBuffer = BufferHandle{ 2, 1 };
    chunk.IndexCount = 36;
    chunk.LocalBounds = Aabb3d(Vec3d(-0.5f, -0.5f, -0.5f), Vec3d(0.5f, 0.5f, 0.5f));
    const ParticleMeshSource meshes{ .Find = [](std::string_view) { return StaticMeshHandle{ 1, 1 }; },
                                     .Get = [&](StaticMeshHandle) { return &chunk; },
                                     .Budget = std::numeric_limits<std::uint32_t>::max() };
    const std::uint32_t budget = sparse ? 65536u : std::numeric_limits<std::uint32_t>::max();
    const CameraRenderData camera = WideCamera();
    const std::string prefix = std::format("particles.{}.n_{}", scenario.Name, particles);
    for (const int workers : { -1, 3, 7, 11 })
    {
        std::unique_ptr<JobSystem> jobs = workers < 0 ? nullptr : std::make_unique<JobSystem>(workers);
        ParticleExtractor extractor;
        ParticleRenderFrame frame;
        std::vector<double> extract;
        std::uint32_t dropped = 0;
        for (int sample = 0; sample < Frames(); ++sample)
        {
            const auto start = Bench::Clock::now();
            extractor.Extract(content.Runtime, camera, nullptr, budget, frame, meshes, jobs.get());
            extract.push_back(Bench::MillisecondsSince(start));
            dropped += frame.EmittersCulled + frame.MeshParticlesOverBudget + frame.MeshParticlesUnresolved
                     + (sparse ? 0 : frame.ParticlesOverBudget);
        }
        EXPECT_EQ(dropped, 0u) << prefix << " dropped work: a failed run, not a fast one";
        const std::string threads = workers < 0 ? std::string("serial") : std::format("threads_{}", workers + 1);
        Recorder.Record(prefix + "." + threads + ".extract_ms", "ms", Bench::Median(extract));
        if (workers < 0)
            Recorder.Record(prefix + ".records", "count",
                            static_cast<double>(frame.Instances.size() + frame.MeshInstances.size()));
    }
}

// The dense population with and without turbulence, stepped serially and
// with 3, 7 and 11 workers beside the caller: what moving wandering particles
// across workers saves. A calm population never moves across them.
void MeasureWorkerSimulation(std::uint32_t particles, bool turbulent)
{
    const Scenario scenario{ turbulent ? "workers_turbulent" : "workers_calm", particles, 32 };
    ParticleTestContent content(LimitsFor(scenario, 16, 8, particles / 8 + particles / 64 + 8));
    std::string emitter = MovingEmitter(particles / 8, 2.0, particles / 8 / 2.0);
    if (turbulent)
        emitter.insert(emitter.rfind('}'), R"(, "turbulence": 0.4, "turbulence_frequency": 2)");
    std::string emitters;
    for (int index = 0; index < 8; ++index)
        emitters += (index == 0 ? "" : ",") + emitter;
    (void)content.Emit(content.Add("asset://bench/air.sdata", "{ \"emitters\": [" + emitters + "] }"), Vec3d::Zero(), 1);
    for (int frame = 0; frame < 160; ++frame)
        content.Advance(kFrame);
    const std::string prefix = std::format("particles.{}.n_{}", scenario.Name, particles);
    for (const int workers : { -1, 3, 7, 11 })
    {
        std::unique_ptr<JobSystem> jobs = workers < 0 ? nullptr : std::make_unique<JobSystem>(workers);
        std::vector<double> simulate;
        std::uint32_t refused = 0;
        for (int sample = 0; sample < Frames(); ++sample)
        {
            const auto start = Bench::Clock::now();
            content.Runtime.Update(content.Effects, kFrame, { .Jobs = jobs.get() });
            simulate.push_back(Bench::MillisecondsSince(start));
            refused += content.Runtime.LastUpdate().RefusedParticles + content.Runtime.LastUpdate().Capped;
        }
        EXPECT_EQ(refused, 0u) << prefix << " refused work: a failed run, not a fast one";
        const std::string threads = workers < 0 ? std::string("serial") : std::format("threads_{}", workers + 1);
        Recorder.Record(prefix + "." + threads + ".simulate_ms", "ms", Bench::Median(simulate));
    }
}

// A dense spray, four emitters (the linked states an instance may hold), fired at
// an aperture: with no link, with one no particle reaches, and through it.
void MeasureLinks(std::uint32_t particles, std::string_view variant)
{
    const Scenario scenario{ std::format("links_{}", variant), particles, 32 };
    ParticleTestContent content(LimitsFor(scenario, 16, 8, particles / 4 + particles / 32 + 8));
    const std::uint32_t perEmitter = particles / 4;
    const std::string emitter = std::format(R"({{ "max_particles": {}, "rate": {}, "duration": 1000,
        "lifetime": [1.5, 2.5], "shape": "cone", "angle": 25, "speed": [4, 8], "drag": 0.5, "gravity": 0.2,
        "size": [0.05, 0.2] }})",
                                            perEmitter + perEmitter / 8 + 8, perEmitter / 2.0);
    (void)content.Emit(content.Add("asset://bench/doorway.sdata",
                                   std::format(R"({{ "emitters": [ {}, {}, {}, {} ] }})", emitter, emitter, emitter, emitter)),
                       Vec3d(0.0f, 1.0f, -1.0f), 1, Vec3d(0.0f, 0.0f, 1.0f));
    const float x = variant == "far" ? 500.0f : 0.0f;
    const ResolvedLink door =
        linked_zones::MakeResolvedLink(LinkId{ 1 }, linked_zones::At(Vec3d(x, 1.0f, 0.0f)),
                                       linked_zones::At(Vec3d(x + 40.0f, 1.0f, 0.0f), 90.0f), Vec2d{ 3.0f, 3.0f });
    ParticleEnvironment environment;
    if (variant != "none")
        environment.Links = std::span<const ResolvedLink>(&door, 1);
    for (int frame = 0; frame < 180; ++frame)
        content.Runtime.Update(content.Effects, kFrame, environment);
    ParticleExtractor extractor;
    ParticleRenderFrame frame;
    Measured measured;
    for (int sample = 0; sample < Frames(); ++sample)
        measured.Sample(content, extractor, frame, WideCamera(), environment);
    if (variant == "through")
    {
        EXPECT_GT(measured.Crossings, 0u) << scenario.Name << " crossed nothing";
    }
    measured.Record(scenario);
}

// SENCHA_PARTICLE_BENCH_SCENARIO names one scenario of the transient (dense_100000_block_32),
// anchored, detail and links groups, to run it alone under a profiler.
bool Picks(std::string_view scenario)
{
    const char* only = std::getenv("SENCHA_PARTICLE_BENCH_SCENARIO");
    return only == nullptr || std::string_view(only).empty() || std::string_view(only) == scenario;
}

bool Wants(std::string_view group)
{
    const char* only = std::getenv("SENCHA_PARTICLE_BENCH_ONLY");
    return only == nullptr || std::string_view(only).empty() || std::string_view(only).find(group) != std::string_view::npos;
}
} // namespace

TEST(ParticleBench, Generate)
{
    const char* out = std::getenv("SENCHA_PARTICLE_BENCH_OUT");
    if (out == nullptr)
        GTEST_SKIP() << "set SENCHA_PARTICLE_BENCH_OUT to record the particle bench (use scripts/bench_particles.sh)";
    const std::filesystem::path json(out);
    if (json.has_parent_path())
        std::filesystem::create_directories(json.parent_path());

    Recorder.Clear();
    if (Wants("transient"))
        for (const std::uint32_t particles : { 10000u, 100000u })
            for (const std::uint32_t blockSize : { 16u, 32u, 64u, 128u, 256u })
            {
                for (const auto& [name, measure] : { std::pair<std::string_view, void (*)(const Scenario&)>{ "dense", MeasureDense },
                                                    { "sparse", MeasureSparse },
                                                    { "churn", MeasureChurn },
                                                    { "decay", MeasureDecay } })
                    if (Picks(std::format("{}_{}_block_{}", name, particles, blockSize)))
                        measure({ std::string(name), particles, blockSize });
            }
    if (Wants("anchored"))
    {
        for (const std::uint32_t emitters : { 400u, 4000u })
            for (const bool farLink : { false, true })
                if (Picks(std::format("attached_{}{}", emitters, farLink ? "_far_link" : "")))
                    MeasureAttached(emitters, farLink);
        if (Picks("distance"))
        {
            MeasureDistance(64, 300.0f);
            MeasureDistance(640, 300.0f);
            MeasureDistance(64, 1200.0f);
        }
        for (const std::uint32_t emitters : { 250u, 2000u })
            for (const ParticleEndPolicy policy : { ParticleEndPolicy::Expire, ParticleEndPolicy::Destroy })
                if (Picks(std::format("zone_detach_{}_{}", emitters,
                                      policy == ParticleEndPolicy::Destroy ? "destroy" : "expire")))
                    MeasureZoneDetach(emitters, policy);
    }
    if (Wants("collision"))
    {
        constexpr std::uint32_t kUnbounded = 1u << 20;
        const std::uint32_t defaultRays = ParticleSettings{}.MaxCollisionRays;
        for (const std::uint32_t particles : { 2000u, 10000u })
        {
            MeasureCollision("free", particles, "", kUnbounded);
            MeasureCollision("under_budget", particles, R"("collides": true, "restitution": 0.4)", kUnbounded);
            MeasureCollision("default_budget_skip", particles, R"("collides": true, "restitution": 0.4)", defaultRays);
            MeasureCollision("default_budget_destroy", particles,
                             R"("collides": true, "restitution": 0.4, "out_of_rays": "destroy")", defaultRays);
        }
        MeasureContactStorm(100);
        for (const bool turbulent : { false, true })
            MeasureTurbulence(100000, turbulent);
        for (const bool moving : { false, true })
            MeasureSpawnCost(moving);
    }
    if (Wants("facing"))
        for (const std::uint32_t particles : { 10000u, 100000u })
            for (const std::string_view facing : { "camera", "velocity", "upright", "flat" })
                MeasureFacing(particles, facing);
    if (Wants("culling"))
        for (const std::uint32_t particles : { 10000u, 100000u })
            for (const bool mostlyOffScreen : { false, true })
                MeasureCulling(particles, mostlyOffScreen);
    if (Wants("ribbon"))
        for (const std::uint32_t particles : { 10000u, 100000u })
            for (const std::string_view render : { "billboard", "ribbon" })
                MeasureRibbon(particles, render);
    if (Wants("mesh"))
        for (const std::uint32_t particles : { 1000u, 10000u })
            for (const std::string_view orient : { "tumble", "velocity" })
                MeasureMesh(particles, orient);
    if (Wants("workers"))
        for (const std::uint32_t particles : { 10000u, 100000u })
            for (const std::string_view variant : { "camera", "velocity", "sorted", "ribbon", "mesh", "sparse_budget" })
                MeasureWorkers(particles, variant);
    if (Wants("workers"))
        for (const std::uint32_t particles : { 10000u, 65536u, 100000u })
            for (const bool turbulent : { false, true })
                MeasureWorkerSimulation(particles, turbulent);
    if (Wants("links"))
        for (const std::uint32_t particles : { 10000u, 50000u })
            for (const std::string_view variant : { "none", "far", "through" })
                MeasureLinks(particles, variant);
    if (Wants("detail"))
    {
        if (Picks("all_in_view"))
            MeasureDetail(2000, "all_in_view", "", false, 250.0f);
        if (Picks("all_in_view_far_link"))
            MeasureDetail(2000, "all_in_view_far_link", "", false, 250.0f, true);
        if (Picks("mostly_unseen_simulate"))
            MeasureDetail(2000, "mostly_unseen_simulate", R"("when_unseen": "simulate")", true, 250.0f);
        if (Picks("mostly_unseen_pause"))
            MeasureDetail(2000, "mostly_unseen_pause", "", true, 250.0f);
        if (Picks("far_quarter_rate"))
            MeasureDetail(2000, "far_quarter_rate", R"("far_distance": 100, "far_rate": 0.25)", false, 250.0f);
    }

    ASSERT_TRUE(Recorder.WriteJson(json)) << "cannot write " << json.generic_string();
    std::filesystem::path csv = json;
    csv.replace_extension(".csv");
    ASSERT_TRUE(Recorder.WriteCsv(csv)) << "cannot write " << csv.generic_string();
}
