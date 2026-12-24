#pragma once

#include <core/logging/RepeatedFailureLog.h>
#include <particles/ParticleAnchoring.h>
#include <particles/ParticleRuntime.h>
#include <physics/PhysicsQueries.h>
#include <render/LinkedViewSelection.h>

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

class ConsoleRegistry;
class DataAssetCache;
class DecalMarks;
class EngineSchedule;
class JobSystem;
class LocalCollisionSets;
class Logger;
class LoggingProvider;
class MaterialCache;
class PhysicsWorld;
class World;
struct ParticleUpdateStats;
struct PresentationSettings;
struct PresentationUpdateContext;

// What surrounds the particles, each optional: a game without physics has no
// collision, a host without presentation settings no wind.
struct ParticleSources
{
    // Queried after the frame's fixed ticks, never during a physics step.
    const PhysicsWorld* Physics = nullptr;
    const PresentationSettings* Presentation = nullptr;
    // The frame lane wandering particles may be moved across.
    JobSystem* Jobs = nullptr;
    const LocalCollisionSets* LocalCollision = nullptr;
    // Where contacts leave their marks, and the marks' materials: with either missing, none is left.
    DecalMarks* Marks = nullptr;
    MaterialCache* Materials = nullptr;
};

// Steps the World's ParticleRuntime once per rendered frame by the simulation's
// presentation time, anchored over the visible partitions and seen from the
// presented camera, and reports when a limit starts and stops refusing.
class ParticleSystem
{
public:
    // `console` holds the render.linked_views.* settings the viewers are planned with.
    ParticleSystem(DataAssetCache& effects, Logger* log, const ConsoleRegistry* console,
                   const ParticleSources& sources = {});

    void PresentationUpdate(PresentationUpdateContext& ctx);

    // What the particles.* cvars set, handed to the runtime each frame.
    ParticleSettings Settings;

private:
    void ReportRefusals(const ParticleUpdateStats& stats);
    void LeaveContactMarks(std::span<const ParticleContactMark> contacts);
    // The presented camera and the camera carried through each aperture the
    // renderer's selection asks a view for, at every depth, whether or not its cap
    // lets that view draw.
    void CollectViewers(const PresentationUpdateContext& ctx);

    DataAssetCache* Effects = nullptr;
    Logger* Log = nullptr;
    const ConsoleRegistry* Console = nullptr;
    std::optional<PhysicsQueries> Collision;
    const PresentationSettings* Presentation = nullptr;
    JobSystem* Jobs = nullptr;
    const LocalCollisionSets* LocalCollision = nullptr;
    DecalMarks* Marks = nullptr;
    MaterialCache* Materials = nullptr;
    ParticleAnchoring Anchoring;
    std::optional<double> LastSeconds;
    std::array<RepeatedFailureLog, 8> Refusals;
    static constexpr std::uint32_t kFramesUntilUnusableMarksAreOver = 600; // emitters strike only now and then
    RepeatedFailureLog UnusableMarks{ kFramesUntilUnusableMarksAreOver };
    std::vector<ParticleViewer> Viewers;
    LinkedViewSelection LinkedViews;
};

// Appends the camera carried through every aperture the renderer's selection asks a
// view for from `eye`, at every depth, under `settings` with the whole budget, drawn or
// not. docs/renderer/linked-views.md, "Particle detail".
void AppendLinkedViewers(LinkedViewSelection& selection, std::span<const ResolvedLink> active,
                         const CameraRenderData& eye, LinkedViewSettings settings, std::vector<ParticleViewer>& out);

// Installs the World's ParticleRuntime, sized by the particles.* cvars, and
// registers the system that steps it. Only where a window presents: a machine
// with nothing to draw holds no particles, and vfx.emit answers Unavailable.
ParticleSystem& RegisterParticleSystem(EngineSchedule& schedule, World& world, DataAssetCache& effects,
                                       ConsoleRegistry& console, LoggingProvider& logging,
                                       const ParticleSources& sources = {});
