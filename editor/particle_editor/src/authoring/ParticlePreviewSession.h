#pragma once

#include "preview/FixedTickPreview.h"

#include <assets/data/DataAssetCache.h>
#include <assets/data/DataAssetLoader.h>
#include <assets/data/DataSourceScope.h>
#include <core/json/JsonValue.h>
#include <math/geometry/3d/Aabb3d.h>
#include <particles/ParticleRuntime.h>
#include <physics/PhysicsWorld.h>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>

class LoggingProvider;
struct RuntimeAssets;

// How the preview's emitter moves, to show trails, distance emission and
// inherited velocity.
enum class ParticlePreviewMotion : std::uint8_t
{
    Still,
    Circle,
    Line,
};

// What one preview tick did.
struct ParticlePreviewTick
{
    std::uint32_t Live = 0;
    std::uint32_t Spawned = 0;
    std::uint32_t Expired = 0;
    std::uint32_t Refused = 0;
    std::uint32_t RaysCast = 0;
    std::uint32_t Contacts = 0;
    // The effect collides and the preview plays it in local space, which it refuses.
    bool LocalCollisionRefused = false;
    // Contact effects the preview cannot play: it holds no effect but the one it shows.
    std::uint32_t ContactEffectsUnplayed = 0;
    // Nothing in the preview can take a mark.
    std::uint32_t ContactMarksNotShown = 0;
    double SimulateMicroseconds = 0.0;
};

// The real ParticleRuntime playing the working document, staged into a cache of
// its own, on fixed ticks of its own clock: nothing else sees it, and the same
// seed and ticks give the same particles (docs/editor/particle-workspace.md).
class ParticlePreviewSession
{
public:
    using Tick = FixedTickPreview<ParticlePreviewTick>::Tick;
    static constexpr std::uint32_t kTickRate = 60;
    // A paused preview replays to the tick it shows after an edit; past this it
    // starts again instead, so an edit never waits on a long replay.
    static constexpr Tick kMaxReplayTicks = 3600;

    ParticlePreviewSession(RuntimeAssets& assets, LoggingProvider& logging, DataRootProvider sources = {});
    ~ParticlePreviewSession();

    ParticlePreviewSession(const ParticlePreviewSession&) = delete;
    ParticlePreviewSession& operator=(const ParticlePreviewSession&) = delete;

    // The effect's whole envelope at `path`, reloaded as the engine reloads it:
    // played from zero, or a paused preview replayed to its tick. False, what
    // played kept, when it does not stage; Error() says why.
    bool Show(std::string_view path, const JsonValue& root);
    void Close();
    [[nodiscard]] bool IsOpen() const { return Effect.IsValid(); }
    [[nodiscard]] const std::string& Error() const { return StageError; }

    void Play() { Clock.Play(); }
    void Pause() { Clock.Pause(); }
    void Step() { Clock.Step(); }
    void Restart() { Clock.Restart(); }
    void RunTo(Tick tick) { Clock.RunTo(tick); }
    [[nodiscard]] bool SetSpeed(double speed) { return Clock.SetSpeed(speed); }
    void Advance(double wallSeconds) { Clock.Advance(wallSeconds, kTickRate); }
    [[nodiscard]] bool IsPlaying() const { return Clock.IsPlaying(); }
    [[nodiscard]] double Speed() const { return Clock.Speed(); }
    [[nodiscard]] Tick Now() const { return Clock.Now(); }
    [[nodiscard]] double Seconds() const { return static_cast<double>(Clock.Now()) / kTickRate; }
    [[nodiscard]] const std::deque<ParticlePreviewTick>& History() const { return Clock.History(); }

    // A finished effect starts again on the next tick.
    void SetLoop(bool loop) { Looping = loop; }
    [[nodiscard]] bool Loops() const { return Looping; }
    // Each takes effect from tick zero.
    void SetSeed(std::uint64_t seed);
    void SetSpace(ParticleSimulationSpace space);
    void SetMotion(ParticlePreviewMotion motion, float extent, float speed);
    // Colliding particles strike the ground under the emitter, a real physics body.
    void SetGround(bool collides);
    [[nodiscard]] bool GroundCollides() const { return Ground; }
    // Only `emitter` plays, the others kept in place so its particles are the
    // ones it draws in the whole effect; none plays them all.
    void SetSolo(std::optional<std::size_t> emitter);
    [[nodiscard]] std::uint64_t Seed() const { return EffectSeed; }
    [[nodiscard]] ParticleSimulationSpace Space() const { return InstanceSpace; }
    [[nodiscard]] ParticlePreviewMotion Motion() const { return Moving; }
    [[nodiscard]] float MotionExtent() const { return Extent; }
    [[nodiscard]] float MotionSpeed() const { return Pace; }
    [[nodiscard]] std::optional<std::size_t> Solo() const { return Soloed; }

    [[nodiscard]] const ParticleRuntime& Runtime() const { return Particles; }
    [[nodiscard]] const ParticleEffect* Compiled() const;
    // Where the emitter is at `tick`.
    [[nodiscard]] ParticleEmitterFrame FrameAt(Tick tick) const;
    [[nodiscard]] ParticleEmitterFrame Frame() const { return FrameAt(Clock.Now()); }
    // What the playing particles cover, their drawn size included, in world space.
    [[nodiscard]] Aabb3d Bounds() const;

private:
    bool Stage();
    // The edit shown again: a paused preview at the tick it shows, a playing one from zero.
    void Rerun();
    [[nodiscard]] bool Rebuild();
    [[nodiscard]] ParticlePreviewTick Run(Tick tick);
    [[nodiscard]] ParticleEffectHandle Start(Tick tick);

    RuntimeAssets& Assets;
    DataRootProvider Sources;
    DataAssetCache Effects;
    DataAssetLoader Loader;
    ParticleRuntime Particles;
    PhysicsWorld Floor;
    DataAssetCacheHandle Effect;
    ParticleEffectHandle Instance;
    std::string Path;
    JsonValue Root;
    std::string StageError;
    std::uint64_t EffectSeed = 1;
    ParticleSimulationSpace InstanceSpace = ParticleSimulationSpace::World;
    ParticlePreviewMotion Moving = ParticlePreviewMotion::Still;
    float Extent = 2.0f;
    float Pace = 3.0f;
    std::optional<std::size_t> Soloed;
    bool Looping = true;
    bool Ground = true;
    FixedTickPreview<ParticlePreviewTick> Clock;
};
