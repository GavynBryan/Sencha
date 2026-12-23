#include <particles/ParticleSystem.h>

#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <assets/data/DataAssetCache.h>
#include <camera/PresentedFrame.h>
#include <core/console/CVarRead.h>
#include <core/console/ConsoleRegistry.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/World.h>
#include <particles/ParticleRuntime.h>
#include <render/PresentationSettings.h>
#include <render/RenderViewFrame.h>
#include <render/extract/Camera.h>
#include <world/WorldGravity.h>
#include <zone/ResolvedLinks.h>

#include <chrono>
#include <cstdint>
#include <format>
#include <iterator>
#include <string>
#include <string_view>
#include <tuple>

namespace
{
std::uint32_t RegisterLimit(ConsoleRegistry& console, const char* name, std::uint32_t fallback, double maximum,
                            const char* help)
{
    (void)console.RegisterCVar({
        .Name = name,
        .Owner = "engine",
        .Type = CVarType::Int,
        .DefaultValue = static_cast<std::int64_t>(fallback),
        .CurrentValue = static_cast<std::int64_t>(fallback),
        .Flags = CVarFlags::InitOnly,
        .Help = help,
        .Source = { "engine" },
        .Min = 1.0,
        .Max = maximum,
    });
    return static_cast<std::uint32_t>(ReadCVarInt(&console, name, fallback));
}

// A limit read every frame, so a change takes effect on the next.
void RegisterLiveLimit(ConsoleRegistry& console, const char* name, std::uint32_t& limit, double maximum,
                       const char* help)
{
    (void)console.RegisterCVar({
        .Name = name,
        .Owner = "engine",
        .Type = CVarType::Int,
        .DefaultValue = static_cast<std::int64_t>(limit),
        .CurrentValue = static_cast<std::int64_t>(limit),
        .Flags = CVarFlags::None,
        .Help = help,
        .Source = { "engine" },
        .Min = 0.0,
        .Max = maximum,
        .OnChange = [&limit](const CVarChangeContext& ctx) {
            limit = static_cast<std::uint32_t>(std::get<std::int64_t>(ctx.NewValue));
        },
    });
    limit = static_cast<std::uint32_t>(ReadCVarInt(&console, name, limit));
}
} // namespace

ParticleSystem::ParticleSystem(DataAssetCache& effects, Logger* log, const ConsoleRegistry* console,
                               const ParticleSources& sources)
    : Effects(&effects)
    , Log(log)
    , Console(console)
    , Presentation(sources.Presentation)
    , Jobs(sources.Jobs)
    , LocalCollision(sources.LocalCollision)
{
    if (sources.Physics != nullptr)
        Collision.emplace(*sources.Physics);
}

void ParticleSystem::PresentationUpdate(PresentationUpdateContext& ctx)
{
    ParticleRuntime* runtime = ctx.Entities.TryGetResource<ParticleRuntime>();
    if (runtime == nullptr)
        return;
    const double now = ctx.Presentation.SimulationSeconds;
    const double elapsed = LastSeconds.has_value() ? now - *LastSeconds : 0.0;
    LastSeconds = now;

    runtime->Settings = Settings;
    CollectViewers(ctx);
    // Presentation update runs after every fixed tick of the frame, so these
    // queries never overlap the physics step (docs/particles/runtime.md, "Collision").
    const ParticleEnvironment environment{
        .Collision = Collision.has_value() ? &*Collision : nullptr,
        .Gravity = WorldGravityOf(ctx.Entities),
        .Wind = Presentation != nullptr ? WindVelocity(Presentation->Wind) : Vec3d::Zero(),
        .Viewers = Viewers,
        .Jobs = Jobs,
        .Links = ActiveLinksOf(ctx.Entities),
        .LocalCollision = LocalCollision,
    };
    const auto start = std::chrono::steady_clock::now();
    runtime->Admit(*Effects);
    Anchoring.Place(ctx.Entities, ctx.Partitions, ctx.Presentation.Alpha, *runtime, *Effects);
    runtime->Advance(*Effects, elapsed, environment);
    runtime->NoteUpdateMilliseconds(
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
    ReportRefusals(runtime->LastUpdate());
}

void ParticleSystem::CollectViewers(const PresentationUpdateContext& ctx)
{
    Viewers.clear();
    if (!ctx.Frame.Valid)
        return;
    // The camera extraction culls by this frame, published before presentation update.
    Viewers.push_back(ParticleViewer{ .View = Frustum::FromViewProjection(ctx.Frame.ViewProjection),
                                      .Position = ctx.Frame.View.Pose.Position });

    const ResolvedLinks* links = ctx.Entities.TryGetResource<ResolvedLinks>();
    if (links == nullptr || links->Active().empty())
        return;
    CameraRenderData eye;
    if (!CameraRenderDataSystem::Build(ctx.Frame, ctx.Entities, eye))
        return;
    AppendLinkedViewers(LinkedViews, links->Active(), eye, ReadLinkedViewSettings(Console), Viewers);
}

void AppendLinkedViewers(LinkedViewSelection& selection, std::span<const ResolvedLink> active,
                         const CameraRenderData& eye, LinkedViewSettings settings, std::vector<ParticleViewer>& out)
{
    // The whole budget, to cover the views the renderer's margin for last frame's views can bring forward.
    settings.MaxViews = kMaxLinkedViews;
    selection.Select(active, {}, eye, settings, {});
    for (const LinkedViewRequest& request : selection.Requests())
        out.push_back(ParticleViewer{ .View = request.Camera.ViewFrustum, .Position = request.Camera.Position });
}

void ParticleSystem::ReportRefusals(const ParticleUpdateStats& stats)
{
    const std::string linkedLimit = std::format("the linked states an effect holds ({})", kMaxLinkedParticleStates);
    const struct
    {
        std::uint32_t Refused;
        std::string_view Limit;
        std::string_view What;
    } limits[] = {
        { stats.RefusedParticles, "particles.capacity", "particles refused" },
        { stats.RefusedEffects, "particles.max_effects", "effects refused" },
        { stats.RefusedRequests, "particles.max_spawn_requests", "requests refused" },
        { stats.RaysRefused, "particles.max_collision_rays or an emitter's max_rays",
          "particles moved by their out_of_rays choice" },
        { stats.RefusedContactEffects, "particles.max_contact_effects, the contact depth or the request limit",
          "contact effects refused" },
        { stats.RefusedLocalCollision, "world space for collision", "local-space starts of colliding effects refused" },
        { stats.RefusedCrossings, linkedLimit,
          "particles expired at an aperture or anchor paths not laid through a link" },
    };
    static_assert(std::size(limits) == std::tuple_size_v<decltype(Refusals)>);
    for (std::size_t index = 0; index < Refusals.size(); ++index)
    {
        if (limits[index].Refused > 0 && Refusals[index].Record() && Log != nullptr)
            Log->Warn("{} reached: {} {} this frame; until it frees", limits[index].Limit, limits[index].Refused,
                      limits[index].What);
        if (const auto ended = Refusals[index].EndPeriod(); ended.has_value() && Log != nullptr)
            Log->Info("{} no longer refusing, after {} frames", limits[index].Limit, ended->Periods);
    }
}

ParticleSystem& RegisterParticleSystem(EngineSchedule& schedule, World& world, DataAssetCache& effects,
                                       ConsoleRegistry& console, LoggingProvider& logging,
                                       const ParticleSources& sources)
{
    const ParticleLimits defaults;
    ParticleLimits limits;
    limits.Particles = RegisterLimit(console, "particles.capacity", defaults.Particles, 1048576.0,
                                     "The most particles alive at once, rounded up to whole blocks. Past it, "
                                     "spawns are refused and counted. Set before startup.");
    limits.BlockSize = RegisterLimit(console, "particles.block_size", defaults.BlockSize, 4096.0,
                                     "Particles per storage block; an emitter holds whole blocks. Set before startup.");
    limits.Effects = RegisterLimit(console, "particles.max_effects", defaults.Effects, 65536.0,
                                   "The most effect instances playing at once. Past it, new ones are refused and "
                                   "counted. Set before startup.");
    limits.SpawnRequests = RegisterLimit(console, "particles.max_spawn_requests", defaults.SpawnRequests, 65536.0,
                                         "The most vfx.emit requests one frame admits. Past it, vfx.emit answers "
                                         "QueueFull. Set before startup.");
    if (!world.HasResource<ParticleRuntime>())
        world.AddResource<ParticleRuntime>(limits);

    ParticleSystem& system = schedule.Register<ParticleSystem>(effects, &logging.GetLogger<ParticleSystem>(), &console, sources);
    (void)console.RegisterCVar({
        .Name = "particles.max_step",
        .Owner = "engine",
        .Type = CVarType::Double,
        .DefaultValue = static_cast<double>(system.Settings.MaxStepSeconds),
        .CurrentValue = static_cast<double>(system.Settings.MaxStepSeconds),
        .Flags = CVarFlags::None,
        .Help = "The most presentation time, in seconds, one frame advances particles. Time past it is dropped: "
                "particles neither move, age nor emit for it.",
        .Source = { "engine" },
        .Min = 0.001,
        .Max = 1.0,
        .OnChange = [&system](const CVarChangeContext& ctx) {
            system.Settings.MaxStepSeconds = static_cast<float>(std::get<double>(ctx.NewValue));
        },
    });
    RegisterLiveLimit(console, "particles.max_collision_rays", system.Settings.MaxCollisionRays, 1048576.0,
                      "The most collision rays every colliding emitter casts in one frame together. Each is promised "
                      "an equal share; a particle needing a ray past it moves by its emitter's out_of_rays choice.");
    RegisterLiveLimit(console, "particles.max_contact_effects", system.Settings.MaxContactEffects, 4096.0,
                      "The most contact effects colliding particles request in one frame. Past it they are refused "
                      "and counted.");
    (void)console.RegisterCVar({
        .Name = "particles.pause_unseen",
        .Owner = "engine",
        .Type = CVarType::Bool,
        .DefaultValue = system.Settings.PauseUnseen,
        .CurrentValue = system.Settings.PauseUnseen,
        .Flags = CVarFlags::None,
        .Help = "Lets placed and attached effects whose policy says so pause while nothing they hold or could "
                "spawn is in view. Off, every effect simulates wherever it is.",
        .Source = { "engine" },
        .OnChange = [&system](const CVarChangeContext& ctx) {
            system.Settings.PauseUnseen = std::get<bool>(ctx.NewValue);
        },
    });
    (void)console.RegisterCVar({
        .Name = "particles.far_distance_scale",
        .Owner = "engine",
        .Type = CVarType::Double,
        .DefaultValue = static_cast<double>(system.Settings.FarDistanceScale),
        .CurrentValue = static_cast<double>(system.Settings.FarDistanceScale),
        .Flags = CVarFlags::None,
        .Help = "Multiplies every effect's far_distance, past which placed and attached effects emit only their "
                "far_rate. 0 turns far emission off.",
        .Source = { "engine" },
        .Min = 0.0,
        .Max = 100.0,
        .OnChange = [&system](const CVarChangeContext& ctx) {
            system.Settings.FarDistanceScale = static_cast<float>(std::get<double>(ctx.NewValue));
        },
    });
    return system;
}
