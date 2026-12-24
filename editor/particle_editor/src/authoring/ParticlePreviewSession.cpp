#include "authoring/ParticlePreviewSession.h"

#include "authoring/ParticleEmitterEdits.h"
#include "data/JsonObjectEdit.h"

#include <assets/runtime/RuntimeAssets.h>
#include <particles/ParticleBounds.h>
#include <physics/PhysicsQueries.h>

#include <chrono>
#include <cmath>
#include <numbers>

namespace
{
constexpr double kTickSeconds = 1.0 / ParticlePreviewSession::kTickRate;

// Every particle any valid effect can hold, so the preview never refuses one
// the game would draw: eight emitters at their most (4.5 MiB while open).
ParticleLimits PreviewLimits()
{
    return { .Particles = static_cast<std::uint32_t>(kMaxParticleEmitters) * kMaxParticlesPerEmitter,
             .BlockSize = 32,
             .Effects = 2,
             .SpawnRequests = 2 };
}

// One static slab whose top is the ground the marks draw at y = 0.
PhysicsWorld GroundWorld()
{
    constexpr float kHalfWidth = 500.0f;
    constexpr float kHalfDepth = 1.0f;
    PhysicsWorld world({ .MaxBodies = 4, .MaxBodyPairs = 16, .MaxContactConstraints = 16 });
    BodyDesc slab;
    slab.Shape = CollisionShape::MakeBox(Vec3d(kHalfWidth, kHalfDepth, kHalfWidth));
    slab.Position = Vec3d(0.0f, -kHalfDepth, 0.0f);
    slab.Layer = CollisionLayer::Static;
    (void)world.AddBody(slab);
    return world;
}

// The distance along a line walked back and forth over `extent`, centred.
float BackAndForth(float travelled, float extent)
{
    if (extent <= 0.0f)
        return 0.0f;
    const float cycle = std::fmod(travelled, 2.0f * extent);
    return (cycle < extent ? cycle : 2.0f * extent - cycle) - extent * 0.5f;
}
} // namespace

ParticlePreviewSession::ParticlePreviewSession(RuntimeAssets& assets, LoggingProvider& logging, DataRootProvider sources)
    : Assets(assets)
    , Sources(std::move(sources))
    , Loader(logging, &assets.DataTypes, &assets.DataSchemas, &Effects)
    , Particles(PreviewLimits())
    , Floor(GroundWorld())
    , Clock({ .Rebuild = [this] { return Rebuild(); },
              .CanRun = [this] { return Effect.IsValid(); },
              .Run = [this](Tick tick) { return Run(tick); } })
{
}

ParticlePreviewSession::~ParticlePreviewSession()
{
    Close();
}

bool ParticlePreviewSession::Show(std::string_view path, const JsonValue& root)
{
    const bool samePath = Effect.IsValid() && path == Path;
    if (!samePath)
        Close();
    Path = std::string(path);
    Root = root;
    if (!Stage())
        return false;
    if (samePath)
        Rerun();
    else
        Clock.Restart();
    return true;
}

void ParticlePreviewSession::Close()
{
    Clock.Close();
    Particles.Clear();
    Instance = {};
    Effect.Reset();
    StageError.clear();
}

bool ParticlePreviewSession::Stage()
{
    JsonValue staged = Root;
    if (JsonValue* data = FindMember(staged, "data"); data != nullptr && Soloed)
        for (std::size_t index = 0; index < ParticleEmitterCount(*data); ++index)
            if (index != *Soloed)
                (void)SetParticleEmitterEnabled(*data, index, false);
    DataSourceScope sources(Sources);
    AssetStaging staging = Loader.StageRoot(AssetRecord{ .Type = AssetType::Data, .Path = Path }, staged,
                                            *Assets.Registry.CatalogSnapshot(), sources.Reader());
    if (!staging.IsValid())
    {
        StageError = staging.Error;
        return false;
    }
    if (Effect.IsValid())
    {
        const AssetReloadOutcome reloaded = Loader.CommitReload(std::move(staging), Assets.Assets);
        StageError = reloaded ? std::string{} : reloaded.Error;
        return static_cast<bool>(reloaded);
    }
    AssetCommitResult<DataAssetHandle> committed = Loader.CommitTyped(std::move(staging), Assets.Assets);
    if (!committed.IsValid())
    {
        StageError = !committed.Error.empty() ? committed.Error
                                              : "depends on '" + committed.FailedDependency + "', which did not load";
        return false;
    }
    Effect = DataAssetCacheHandle(&Effects, committed.Handle, DataAssetCacheHandle::NoAttach);
    StageError.clear();
    return true;
}

void ParticlePreviewSession::Rerun()
{
    if (!Clock.IsPlaying() && Clock.Now() <= kMaxReplayTicks)
        Clock.Replay();
    else
        Clock.Restart();
}

void ParticlePreviewSession::SetSeed(std::uint64_t seed)
{
    EffectSeed = seed == 0 ? 1 : seed;
    if (IsOpen())
        Rerun();
}

void ParticlePreviewSession::SetSpace(ParticleSimulationSpace space)
{
    InstanceSpace = space;
    if (IsOpen())
        Rerun();
}

void ParticlePreviewSession::SetMotion(ParticlePreviewMotion motion, float extent, float speed)
{
    Moving = motion;
    Extent = std::max(0.0f, extent);
    Pace = std::max(0.0f, speed);
    if (IsOpen())
        Rerun();
}

void ParticlePreviewSession::SetGround(bool collides)
{
    Ground = collides;
    if (IsOpen())
        Rerun();
}

void ParticlePreviewSession::SetSolo(std::optional<std::size_t> emitter)
{
    Soloed = emitter;
    if (IsOpen() && Stage())
        Rerun();
}

const ParticleEffect* ParticlePreviewSession::Compiled() const
{
    return Effect.IsValid() ? Effects.TryGet<ParticleEffect>(Effect.GetToken(), kParticleEffectType) : nullptr;
}

ParticleEmitterFrame ParticlePreviewSession::FrameAt(Tick tick) const
{
    ParticleEmitterFrame frame;
    const float travelled = Pace * static_cast<float>(static_cast<double>(tick) * kTickSeconds);
    if (Moving == ParticlePreviewMotion::Circle && Extent > 0.0f)
    {
        const float angle = travelled / Extent;
        frame.Origin = Vec3d(std::cos(angle) * Extent, 0.0f, std::sin(angle) * Extent);
        frame.Rotation = Quatf::FromAxisAngle(Vec3d::Up(), -angle);
    }
    else if (Moving == ParticlePreviewMotion::Line)
        frame.Origin = Vec3d(BackAndForth(travelled, Extent), 0.0f, 0.0f);
    return frame;
}

bool ParticlePreviewSession::Rebuild()
{
    Particles.Clear();
    Instance = {};
    if (!Effect.IsValid())
        return false;
    Instance = Start(0);
    return Instance.IsValid();
}

ParticleEffectHandle ParticlePreviewSession::Start(Tick tick)
{
    const ParticleEmitterFrame frame = FrameAt(tick);
    return Particles.Start(Effects, { .Effect = Effect.GetToken(),
                                      .Point = frame.Origin,
                                      .Normal = frame.Axis,
                                      .Seed = EffectSeed,
                                      .Kind = ParticleInstanceKind::Held,
                                      .Space = InstanceSpace });
}

ParticlePreviewTick ParticlePreviewSession::Run(Tick tick)
{
    const auto began = std::chrono::steady_clock::now();
    Particles.Admit(Effects);
    if (!Particles.Contains(Instance) && Looping)
        Instance = Start(tick);
    // The preview places its instance each tick, as anchoring places one that follows an entity.
    Particles.Place(Instance, FrameAt(tick), 0);
    const PhysicsQueries floor(Floor);
    Particles.Advance(Effects, tick == 0 ? 0.0 : kTickSeconds,
                      ParticleEnvironment{ .Collision = Ground ? &floor : nullptr });
    const ParticleUpdateStats& stats = Particles.LastUpdate();
    return { .Live = Particles.LiveParticles(),
             .Spawned = stats.Spawned,
             .Expired = stats.Expired,
             .Refused = stats.RefusedParticles,
             .RaysCast = stats.RaysCast,
             .Contacts = stats.Collisions,
             .LocalCollisionRefused = stats.RefusedLocalCollision > 0,
             .ContactEffectsUnplayed = stats.UnresolvedEffects,
             .ContactMarksNotShown = stats.ContactMarks,
             .SimulateMicroseconds =
                 std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - began).count() };
}

Aabb3d ParticlePreviewSession::Bounds() const
{
    Aabb3d bounds = Aabb3d::Empty();
    Particles.ForEachEmitter([&](const ParticleEmitterView& view) { bounds.ExpandToInclude(ParticleDrawnBounds(view)); });
    return bounds;
}
