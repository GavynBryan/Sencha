#pragma once

#include <core/logging/RepeatedFailureLog.h>
#include <particles/ParticleAnchoring.h>
#include <particles/ParticleRuntime.h>
#include <physics/PhysicsQueries.h>
#include <render/LinkedViewSelection.h>

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

class ConsoleRegistry;
class DataAssetCache;
class EngineSchedule;
class JobSystem;
class LocalCollisionSets;
class Logger;
class LoggingProvider;
class PhysicsWorld;
class World;
struct ParticleUpdateStats;
struct PresentationSettings;
struct PresentationUpdateContext;

// What the particles' surroundings are read from, each optional: a game without
// physics has no collision, a host without presentation settings no wind.
struct ParticleSources
{
    // Queried after the frame's fixed ticks, never during a physics step.
    const PhysicsWorld* Physics = nullptr;
    const PresentationSettings* Presentation = nullptr;
    // The frame lane wandering particles may be moved across.
    JobSystem* Jobs = nullptr;
    const LocalCollisionSets* LocalCollision = nullptr;
};

// Steps the World's ParticleRuntime once per rendered frame by the simulation's
// presentation time, anchored over the visible partitions and seen from the
// presented camera, and reports when a limit starts and stops refusing.
class ParticleSystem
{
public:
    ParticleSystem(DataAssetCache& effects, Logger* log, const ParticleSources& sources = {});

    void PresentationUpdate(PresentationUpdateContext& ctx);

    // What the particles.* cvars set, handed to the runtime each frame.
    ParticleSettings Settings;

private:
    void ReportRefusals(const ParticleUpdateStats& stats);
    // The presented camera and the camera carried through each link it looks
    // into, whether or not the renderer's cap lets that view draw.
    void CollectViewers(const PresentationUpdateContext& ctx);

    DataAssetCache* Effects = nullptr;
    Logger* Log = nullptr;
    std::optional<PhysicsQueries> Collision;
    const PresentationSettings* Presentation = nullptr;
    JobSystem* Jobs = nullptr;
    const LocalCollisionSets* LocalCollision = nullptr;
    ParticleAnchoring Anchoring;
    std::optional<double> LastSeconds;
    std::array<RepeatedFailureLog, 7> Refusals;
    std::vector<ParticleViewer> Viewers;
    LinkedViewSelection LinkedViews;
};

// Installs the World's ParticleRuntime, sized by the particles.* cvars, and
// registers the system that steps it. Only where a window presents: a machine
// with nothing to draw holds no particles, and vfx.emit answers Unavailable.
ParticleSystem& RegisterParticleSystem(EngineSchedule& schedule, World& world, DataAssetCache& effects,
                                       ConsoleRegistry& console, LoggingProvider& logging,
                                       const ParticleSources& sources = {});
