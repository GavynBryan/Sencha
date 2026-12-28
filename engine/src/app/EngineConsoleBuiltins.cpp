#include <app/EngineConsoleBuiltins.h>

#include <app/DefaultRenderPipeline.h>
#include <audio/AudioService.h>
#include <attach/AttachedLight.h>
#include <camera/CameraBobState.h>
#include <camera/CameraFovScale.h>
#include <camera/CameraRightingState.h>
#include <camera/CameraShake.h>
#include <camera/CameraTiltState.h>
#include <controller/LookOrientation.h>
#include <ecs/World.h>
#include <platform/SdlWindow.h>
#include <render/MeshTints.h>
#include <core/console/ConsoleRegistry.h>
#include <core/console/ConsoleService.h>
#include <core/console/CVarRead.h>
#include <core/logging/LoggingProvider.h>
#include <debug/DebugService.h>
#include <debug/DebugUiScale.h>
#include <runtime/FrameDriver.h>
#include <runtime/RuntimeFrameLoop.h>

#ifdef SENCHA_ENABLE_RENDER_PROFILING
#include <profiling/RenderCapture.h>

#include <charconv>
#include <fstream>
#endif

#include <algorithm>
#include <cmath>
#include <span>
#include <string_view>
#include <variant>

namespace EngineConsoleBuiltins
{
    void RegisterLoggingCVars(ConsoleRegistry& registry, LoggingProvider& logging)
    {
        std::vector<std::string> levels;
        for (const EnumValue<LogLevel>& level : EnumSchema<LogLevel>::Values)
            levels.emplace_back(level.Name);
        const std::string current(FindEnumValue(logging.GetMinLevel())->Name);

        // Not archived: a level saved by one run would quietly hide the next one's messages.
        registry.RegisterCVar({
            .Name = "log.level",
            .Owner = "engine",
            .Type = CVarType::String,
            .DefaultValue = current,
            .CurrentValue = current,
            .Help = "The least severe message that is logged.",
            .Source = { "engine config" },
            .EnumValues = std::move(levels),
            .OnChange = [&logging](const CVarChangeContext& ctx) {
                if (const std::optional<LogLevel> level = ParseLogLevel(std::get<std::string>(ctx.NewValue)))
                    logging.SetMinLevel(*level);
            },
        });
    }

    void RegisterConsoleCVars(ConsoleRegistry& registry,
                              DebugService& debug,
                              EngineConsoleConfig& config)
    {
        registry.RegisterCVar({
            .Name = "console.ui_enabled",
            .Owner = "engine",
            .Type = CVarType::Bool,
            .DefaultValue = config.UiEnabled,
            .CurrentValue = config.UiEnabled,
            .Flags = CVarFlags::Archive,
            .Help = "Whether the engine creates its debug overlay frontend. Read once at startup.",
            .Source = { "engine config" },
        });

        registry.RegisterCVar({
            .Name = "console.open",
            .Owner = "engine",
            .Type = CVarType::Bool,
            .DefaultValue = false,
            .CurrentValue = debug.IsOpen(),
            .Flags = CVarFlags::Transient,
            .Help = "Whether the debug console UI is open.",
            .Source = { "debug service" },
            .OnChange = [&debug](const CVarChangeContext& ctx) {
                if (std::get<bool>(ctx.NewValue))
                    debug.Open();
                else
                    debug.Close();
            },
        });

        debug.SetOpenChangedCallback([&registry](bool open) {
            (void)registry.SetCVar(
                "console.open",
                open,
                { .Description = "debug service" },
                ConsolePhase::EngineReady,
                true);
        });

        registry.RegisterCVar({
            .Name = "console.pause_on_open",
            .Owner = "engine",
            .Type = CVarType::Bool,
            .DefaultValue = config.PauseOnOpen,
            .CurrentValue = config.PauseOnOpen,
            .Flags = CVarFlags::Archive,
            .Help = "Whether the simulation stops while the debug overlay is open. A live network "
                    "session never stops, and gameplay input is always quiet.",
            .Source = { "engine config" },
            .OnChange = [&config](const CVarChangeContext& ctx) {
                config.PauseOnOpen = std::get<bool>(ctx.NewValue);
            },
        });

        registry.RegisterCVar({
            .Name = "debug.ui.scale",
            .Owner = "engine",
            .Type = CVarType::Int,
            .DefaultValue = std::int64_t{ 0 },
            .CurrentValue = std::int64_t{ 0 },
            .Flags = CVarFlags::Archive,
            .Help = "How many times its own size the debug overlay is drawn, in whole numbers. "
                    "0 follows the display's scale. Takes effect at the next start.",
            .Source = { "engine" },
            .Min = 0.0,
            .Max = static_cast<double>(kLargestDebugUiScale),
        });

        registry.RegisterCVar({
            .Name = "console.history_capacity",
            .Owner = "engine",
            .Type = CVarType::Int,
            .DefaultValue = static_cast<std::int64_t>(config.HistoryCapacity),
            .CurrentValue = static_cast<std::int64_t>(config.HistoryCapacity),
            .Flags = CVarFlags::Archive,
            .Help = "Maximum number of command history entries frontends should keep.",
            .Source = { "engine config" },
            .Min = 1.0,
        });
    }

    int ReadDebugUiScale(const ConsoleRegistry& registry)
    {
        const CVarMetadata* scale = registry.FindCVar("debug.ui.scale");
        return scale != nullptr ? static_cast<int>(std::get<std::int64_t>(scale->CurrentValue)) : 0;
    }

    void RegisterRuntimeCVars(ConsoleRegistry& registry,
                              RuntimeFrameLoop& runtimeLoop,
                              EngineRuntimeConfig& runtimeConfig)
    {
        const auto registerRenderDouble = [&registry](const char* name,
                                                       double defaultValue,
                                                       const char* help,
                                                       std::optional<double> min = {},
                                                       std::optional<double> max = {}) {
            registry.RegisterCVar({
                .Name = name,
                .Owner = "engine",
                .Type = CVarType::Double,
                .DefaultValue = defaultValue,
                .CurrentValue = defaultValue,
                .Flags = CVarFlags::Archive,
                .Help = help,
                .Source = { "renderer defaults" },
                .Min = min,
                .Max = max,
            });
        };

        registerRenderDouble("render.ambient.sky_r", 0.10,
                             "Ambient sky tint red channel in linear space.", 0.0);
        registerRenderDouble("render.ambient.sky_g", 0.12,
                             "Ambient sky tint green channel in linear space.", 0.0);
        registerRenderDouble("render.ambient.sky_b", 0.15,
                             "Ambient sky tint blue channel in linear space.", 0.0);
        registerRenderDouble("render.ambient.ground_r", 0.04,
                             "Ambient ground tint red channel in linear space.", 0.0);
        registerRenderDouble("render.ambient.ground_g", 0.03,
                             "Ambient ground tint green channel in linear space.", 0.0);
        registerRenderDouble("render.ambient.ground_b", 0.02,
                             "Ambient ground tint blue channel in linear space.", 0.0);
        registerRenderDouble("render.style.diffuse_wrap", 0.25,
                             "Diffuse wrap applied to direct lighting.", 0.0, 1.0);
        registerRenderDouble("render.style.min_ambient", 0.0,
                             "Minimum ambient channel value after hemispheric lighting.", 0.0);
        registerRenderDouble("render.exposure", 1.0,
                             "Linear exposure multiplier applied before output mapping.", 0.0);
        registerRenderDouble("render.tonemap.knee", 0.8,
                             "Output shoulder knee. Values below the knee remain unchanged.",
                             0.0, 0.999);
        registerRenderDouble("render.shadow.darkness", 1.0,
                             "Global shadow attenuation. One preserves full shadow darkness.",
                             0.0, 1.0);
        registerRenderDouble("render.shadow.softness", 1.0,
                             "Global multiplier for shadow filter width.", 0.0);
        registerRenderDouble("render.shadow.bias_const", 4.0,
                             "Constant depth bias for shadow caster rendering.", 0.0);
        registerRenderDouble("render.shadow.bias_slope", 2.0,
                             "Slope-scaled depth bias for shadow caster rendering.", 0.0);
        registerRenderDouble("render.shadow.max_spot", 8.0,
                             "Resident spot shadow slot budget.", 0.0, 8.0);
        registerRenderDouble("render.shadow.max_point", 4.0,
                             "Resident point shadow cube budget.", 0.0, 4.0);
        registerRenderDouble("render.shadow.max_views_per_frame", 12.0,
                             "Shadow depth views rendered per frame. Zero removes the clamp.",
                             0.0);
        registerRenderDouble("render.shadow.min_invalidated_views_per_frame", 1.0,
                             "Views reserved per frame for invalidated cached shadows.", 0.0);
        registerRenderDouble("render.particles.max_instances", static_cast<double>(kDefaultParticleInstanceBudget),
                             "Particles drawn per frame at most. Past it the farthest emitters' particles are "
                             "dropped and counted; 32 bytes each come from the frame scratch's shared space.",
                             0.0, 1048576.0);
        registerRenderDouble("render.particles.max_mesh_instances",
                             static_cast<double>(kDefaultParticleMeshInstanceBudget),
                             "Mesh particles drawn per frame at most. Past it the farthest emitters' meshes are "
                             "dropped and counted; 32 bytes each come from the frame scratch's shared space.",
                             0.0, 1048576.0);

        registry.RegisterCVar({
            .Name = "render.refraction",
            .Owner = "engine",
            .Type = CVarType::Bool,
            .DefaultValue = true,
            .CurrentValue = true,
            .Flags = CVarFlags::Archive,
            .Help = "Whether a surface such as a fluid's bends what is seen through it. A frame with one in view "
                    "copies its scene once for it, which what mirrors the screen reads too: off, nothing does.",
            .Source = { "renderer defaults" },
        });

        const LinkedViewSettings linkedViews;
        const LinkedViewSurfaceLook linkedSurfaces;
        registerRenderDouble("render.linked_views.max", static_cast<double>(linkedViews.MaxViews),
                             "Views through links drawn per frame, a view seen through another included. Past it "
                             "the apertures covering the least screen show the flat surface and are counted as "
                             "dropped.",
                             0.0, static_cast<double>(kMaxLinkedViews));
        registerRenderDouble("render.linked_views.max_depth", static_cast<double>(linkedViews.MaxDepth),
                             "Links an aperture may be seen through and still show a view; deeper ones show the "
                             "flat surface. 1 draws no view inside another.",
                             1.0, static_cast<double>(kMaxLinkedViewDepth));
        registerRenderDouble("render.linked_views.scale", 1.0,
                             "A linked view's target as a share of the scene's extent, clamped to [0.25, 1].",
                             0.25, 1.0);
        registerRenderDouble("render.linked_views.min_area", static_cast<double>(linkedViews.MinArea),
                             "Share of the screen an aperture must cover to ask for a view; below it, the flat "
                             "surface.",
                             0.0, 1.0);
        registerRenderDouble("render.linked_views.nested_min_area", static_cast<double>(linkedViews.NestedMinArea),
                             "Share of the screen an aperture seen through a link must cover, clipped to the view "
                             "it is seen in, to ask for a view; below it, the flat surface.",
                             0.0, 1.0);
        registerRenderDouble("render.reflections.faces_per_frame", 1.0,
                             "Faces drawn per frame of the pictures that surfaces in a reflection volume show; a room's "
                             "picture has six. 0 takes no new pictures.",
                             0.0, static_cast<double>(kReflectionCubeFaces));
        registry.RegisterCVar({
            .Name = "render.reflections.on_screen",
            .Owner = "engine",
            .Type = CVarType::Bool,
            .DefaultValue = true,
            .CurrentValue = true,
            .Flags = CVarFlags::Archive,
            .Help = "Whether a fluid mirrors what is on screen, moving things included, before the picture of the "
                    "room. Needs render.refraction, whose copy of the scene it reads.",
            .Source = { "renderer defaults" },
        });
        registry.RegisterCVar({
            .Name = "render.reflections.polished_on_screen",
            .Owner = "engine",
            .Type = CVarType::Bool,
            .DefaultValue = true,
            .CurrentValue = true,
            .Flags = CVarFlags::Archive,
            .Help = "Whether polished floors, tiles and metal mirror what is on screen, moving things included, before "
                    "the picture of the room. Needs render.refraction, whose copy of the scene it reads.",
            .Source = { "renderer defaults" },
        });
        registerRenderDouble("render.light_images.max", static_cast<double>(kMaxLightImages),
                             "Lights carried through links drawn per view. Past it the ones lighting least of the "
                             "screen are dropped and counted.",
                             0.0, static_cast<double>(kMaxLightImages));
        registerRenderDouble("render.light_images.max_shadowed", static_cast<double>(kDefaultShadowedLightImages),
                             "Lights carried through links that cast shadows, per frame. Past it they draw without "
                             "theirs, which lights what a wall between the light and the aperture should keep dark.",
                             0.0, static_cast<double>(kMaxLightImages));
        registerRenderDouble("render.linked_views.fallback_r", static_cast<double>(linkedSurfaces.FallbackColor.X),
                             "Flat surface red, linear: an aperture with no view to show.", 0.0, 1.0);
        registerRenderDouble("render.linked_views.fallback_g", static_cast<double>(linkedSurfaces.FallbackColor.Y),
                             "Flat surface green, linear.", 0.0, 1.0);
        registerRenderDouble("render.linked_views.fallback_b", static_cast<double>(linkedSurfaces.FallbackColor.Z),
                             "Flat surface blue, linear.", 0.0, 1.0);

        registry.RegisterCVar({
            .Name = "render.tonemap",
            .Owner = "engine",
            .Type = CVarType::Bool,
            .DefaultValue = true,
            .CurrentValue = true,
            .Flags = CVarFlags::Archive,
            .Help = "Enables the renderer output shoulder.",
            .Source = { "renderer defaults" },
        });

        registry.RegisterCVar({
            .Name = "render.baked_direct.enabled",
            .Owner = "engine",
            .Type = CVarType::Bool,
            .DefaultValue = true,
            .CurrentValue = true,
            .Flags = CVarFlags::Archive,
            .Help = "Adds the baked static direct diffuse lightmap term in the "
                    "forward shader. Off isolates dynamic lighting for A/B.",
            .Source = { "renderer defaults" },
        });

        registry.RegisterCVar({
            .Name = "render.ao.enabled",
            .Owner = "engine",
            .Type = CVarType::Bool,
            .DefaultValue = true,
            .CurrentValue = true,
            .Flags = CVarFlags::Archive,
            .Help = "Modulates the ambient term by the zone's baked AO plane. "
                    "Off yields byte-identical direct lighting and shadows.",
            .Source = { "renderer defaults" },
        });

        registry.RegisterCVar({
            .Name = "render.sky.enabled",
            .Owner = "engine",
            .Type = CVarType::Bool,
            .DefaultValue = true,
            .CurrentValue = true,
            .Flags = CVarFlags::Archive,
            .Help = "Draws the background from the render.ambient.sky/ground "
                    "hemisphere instead of a flat clear. Off restores the flat "
                    "background in both the game and editor viewports.",
            .Source = { "renderer defaults" },
        });

        registry.RegisterCVar({
            .Name = "time.timescale",
            .Owner = "engine",
            .Type = CVarType::Double,
            .DefaultValue = 1.0,
            .CurrentValue = static_cast<double>(runtimeLoop.GetSimulationTimescale()),
            // Replicated because a per-client timescale in a session is a
            // desync by construction: everyone's simulation has to advance at
            // the same rate as the authority's or they are watching different
            // worlds. Outside a session this is unchanged.
            .Flags = CVarFlags::Transient | CVarFlags::Replicated,
            .Help = "Scales wall time entering the tick accumulator: 0.5 is "
                    "half speed, 2 is double, 0 pauses. Tick delta is "
                    "unchanged, so per-tick behavior stays deterministic.",
            .Source = { "runtime loop" },
            .Min = 0.0,
            .OnChange = [&runtimeLoop](const CVarChangeContext& ctx) {
                runtimeLoop.SetSimulationTimescale(
                    static_cast<float>(std::get<double>(ctx.NewValue)));
            },
        });

        registry.RegisterCVar({
            .Name = "time.cadence_lock",
            .Owner = "engine",
            .Type = CVarType::Bool,
            .DefaultValue = true,
            .CurrentValue = runtimeLoop.GetWallClock().GetCadenceLock().IsEnabled(),
            .Flags = CVarFlags::Archive,
            .Help = "Snap measured frame deltas to the display cadence, "
                    "removing scheduler noise before it reaches tick "
                    "scheduling and interpolation. Off consumes deltas as "
                    "measured.",
            .Source = { "runtime loop" },
            .OnChange = [&runtimeLoop](const CVarChangeContext& ctx) {
                runtimeLoop.GetWallClock().GetCadenceLock().SetEnabled(
                    std::get<bool>(ctx.NewValue));
            },
        });

        registry.RegisterCVar({
            .Name = "time.cadence_lock_tolerance",
            .Owner = "engine",
            .Type = CVarType::Double,
            .DefaultValue = 0.25,
            .CurrentValue = runtimeLoop.GetWallClock().GetCadenceLock().Tolerance(),
            .Flags = CVarFlags::Archive,
            .Help = "How far a measured delta may sit from a whole number of "
                    "display periods and still snap, as a fraction of the "
                    "period. Deltas outside it pass through as real hitches.",
            .Source = { "runtime loop" },
            .Min = 0.0,
            .Max = 0.5,
            .OnChange = [&runtimeLoop](const CVarChangeContext& ctx) {
                runtimeLoop.GetWallClock().GetCadenceLock().SetTolerance(
                    std::get<double>(ctx.NewValue));
            },
        });

        registry.RegisterCVar({
            .Name = "time.fixed_tick_rate",
            .Owner = "engine",
            .Type = CVarType::Double,
            .DefaultValue = runtimeConfig.FixedTickRate,
            .CurrentValue = runtimeConfig.FixedTickRate,
            // Verified at the handshake rather than synchronized: a tick rate
            // cannot change live, so a mismatch refuses admission instead of
            // growing sync machinery. Replicated marks it as the session's to
            // decide for the same reason the gate checks it.
            .Flags = CVarFlags::Archive | CVarFlags::InitOnly | CVarFlags::Replicated,
            .Help = "Fixed simulation tick rate. Init-only once systems are registered.",
            .Source = { "engine config" },
            .Min = 0.001,
            .OnChange = [&runtimeLoop, &runtimeConfig](const CVarChangeContext& ctx) {
                runtimeConfig.FixedTickRate = std::get<double>(ctx.NewValue);
                runtimeLoop.GetSimulationClock().SetFixedTickRate(runtimeConfig.FixedTickRate);
            },
        });

        registry.RegisterCVar({
            .Name = "time.max_ticks_per_frame",
            .Owner = "engine",
            .Type = CVarType::Int,
            .DefaultValue = static_cast<std::int64_t>(runtimeConfig.MaxFixedTicksPerFrame),
            .CurrentValue = static_cast<std::int64_t>(runtimeConfig.MaxFixedTicksPerFrame),
            .Flags = CVarFlags::Archive,
            .Help = "Most fixed ticks one frame may run while catching up. "
                    "Ticks beyond it are dropped, so simulation falls behind "
                    "wall time rather than spiralling after a stall.",
            .Source = { "engine config" },
            .Min = 1.0,
            .OnChange = [&runtimeLoop, &runtimeConfig](const CVarChangeContext& ctx) {
                runtimeConfig.MaxFixedTicksPerFrame =
                    static_cast<int>(std::get<std::int64_t>(ctx.NewValue));
                runtimeLoop.SetMaxFixedTicksPerFrame(
                    static_cast<uint32_t>(runtimeConfig.MaxFixedTicksPerFrame));
            },
        });

        registry.RegisterCVar({
            .Name = "time.max_frame_delta",
            .Owner = "engine",
            .Type = CVarType::Double,
            .DefaultValue = runtimeConfig.MaxFrameWallDeltaSeconds,
            .CurrentValue = runtimeConfig.MaxFrameWallDeltaSeconds,
            .Flags = CVarFlags::Archive,
            .Help = "Most elapsed wall time one frame may contribute to the "
                    "tick accumulator, in seconds.",
            .Source = { "engine config" },
            .Min = 0.001,
            .OnChange = [&runtimeLoop, &runtimeConfig](const CVarChangeContext& ctx) {
                runtimeConfig.MaxFrameWallDeltaSeconds = std::get<double>(ctx.NewValue);
                runtimeLoop.SetMaxFrameWallDeltaSeconds(runtimeConfig.MaxFrameWallDeltaSeconds);
            },
        });

        registry.RegisterCVar({
            .Name = "transform.force_full_propagation",
            .Owner = "engine",
            .Type = CVarType::Bool,
            .DefaultValue = runtimeConfig.TransformForceFullPropagation,
            .CurrentValue = runtimeConfig.TransformForceFullPropagation,
            .Flags = CVarFlags::Transient,
            .Help = "Rebuild the transform propagation order every sweep instead "
                    "of on hierarchy change. Diagnostic: if a wrong transform "
                    "disappears when this is on, scoped invalidation is missing a "
                    "change.",
            .Source = { "engine defaults" },
            .OnChange = [&runtimeConfig](const CVarChangeContext& ctx) {
                runtimeConfig.TransformForceFullPropagation =
                    std::get<bool>(ctx.NewValue);
            },
        });
    }

    void RegisterFramePacingCVars(ConsoleRegistry& registry,
                                  EngineRuntimeConfig& runtimeConfig,
                                  std::unique_ptr<FrameDriver>& frameDriver)
    {
        registry.RegisterCVar({
            .Name = "r.target_fps",
            .Owner = "engine",
            .Type = CVarType::Double,
            .DefaultValue = runtimeConfig.TargetFps,
            .CurrentValue = runtimeConfig.TargetFps,
            .Flags = CVarFlags::Archive,
            .Help = "Frame pacing target in frames per second. 0 disables pacing.",
            .Source = { "engine config" },
            .Min = 0.0,
            .OnChange = [&runtimeConfig, &frameDriver](const CVarChangeContext& ctx) {
                runtimeConfig.TargetFps = std::get<double>(ctx.NewValue);
                if (frameDriver)
                    frameDriver->SetTargetFps(runtimeConfig.TargetFps);
            },
        });
    }

    void RegisterRunControlCVars(ConsoleRegistry& registry,
                                 std::uint64_t& exitAfterFrames,
                                 std::string& frameTraceOutput,
                                 double& frameDelayMs,
                                 std::uint64_t& frameDelayPeriod)
    {
        registry.RegisterCVar({
            .Name = "app.exit_after_frames",
            .Owner = "engine",
            .Type = CVarType::Int,
            .DefaultValue = std::int64_t{ 0 },
            .CurrentValue = std::int64_t{ 0 },
            .Flags = CVarFlags::Transient,
            .Help = "Request exit once this many rendered frames have been "
                    "driven -- not fixed ticks, which vary per frame. 0 runs "
                    "until a quit request. For bounded, unattended runs.",
            .Source = { "engine defaults" },
            .Min = 0.0,
            .OnChange = [&exitAfterFrames](const CVarChangeContext& ctx) {
                const std::int64_t value = std::get<std::int64_t>(ctx.NewValue);
                exitAfterFrames =
                    value > 0 ? static_cast<std::uint64_t>(value) : 0;
            },
        });

        registry.RegisterCVar({
            .Name = "frame.trace.output",
            .Owner = "engine",
            .Type = CVarType::String,
            .DefaultValue = std::string{},
            .CurrentValue = std::string{},
            .Flags = CVarFlags::Transient,
            .Help = "When non-empty, frame phase timings are traced and written "
                    "as chrome://tracing JSON to this path at shutdown.",
            .Source = { "engine defaults" },
            .OnChange = [&frameTraceOutput](const CVarChangeContext& ctx) {
                frameTraceOutput = std::get<std::string>(ctx.NewValue);
            },
        });

        registry.RegisterCVar({
            .Name = "app.frame_delay_ms",
            .Owner = "engine",
            .Type = CVarType::Double,
            .DefaultValue = 0.0,
            .CurrentValue = 0.0,
            .Flags = CVarFlags::Transient,
            .Help = "Hold a frame this long after its input, as slow frame work "
                    "would, every app.frame_delay_period frames. 0 is off. For "
                    "reproducing hitches and slow frames in pacing measurements.",
            .Source = { "engine defaults" },
            .Min = 0.0,
            .OnChange = [&frameDelayMs](const CVarChangeContext& ctx) {
                frameDelayMs = std::get<double>(ctx.NewValue);
            },
        });

        registry.RegisterCVar({
            .Name = "app.frame_delay_period",
            .Owner = "engine",
            .Type = CVarType::Int,
            .DefaultValue = std::int64_t{ 1 },
            .CurrentValue = std::int64_t{ 1 },
            .Flags = CVarFlags::Transient,
            .Help = "Frames between delayed frames for app.frame_delay_ms; 1 "
                    "delays every frame.",
            .Source = { "engine defaults" },
            .Min = 1.0,
            .OnChange = [&frameDelayPeriod](const CVarChangeContext& ctx) {
                const std::int64_t period = std::get<std::int64_t>(ctx.NewValue);
                frameDelayPeriod = period > 1 ? static_cast<std::uint64_t>(period) : 1;
            },
        });
    }

    // Writes one setting of a presented effect's World resource, which the effect reads each frame.
    template <typename State, typename Settings>
    auto WritesSetting(World* world, float Settings::* setting)
    {
        return [world, setting](const CVarChangeContext& ctx) {
            if (State* state = world->TryGetResource<State>())
                state->Settings.*setting = static_cast<float>(std::get<double>(ctx.NewValue));
        };
    }

    std::string BusVolumeCVar(const BusSlider& slider)
    {
        return "audio.bus_volume." + slider.Setting;
    }

    static void RegisterBusVolume(ConsoleRegistry& registry, AudioService& audio, const BusSlider& slider)
    {
        registry.RegisterCVar({
            .Name = BusVolumeCVar(slider),
            .Owner = "engine",
            .Type = CVarType::Double,
            .DefaultValue = 1.0,
            .CurrentValue = static_cast<double>(audio.GetPlayerVolume(slider.Bus)),
            .Flags = CVarFlags::Archive,
            .Help = "The player's volume for '" + slider.Label + "', over the game's own mix.",
            .Source = { "player settings" },
            .Min = 0.0,
            .Max = 1.0,
            .OnChange = [&audio, bus = slider.Bus](const CVarChangeContext& ctx) {
                (void)audio.SetPlayerVolume(bus, static_cast<float>(std::get<double>(ctx.NewValue)));
            },
        });
    }

    void RegisterPlayerSettingCVars(ConsoleRegistry& registry,
                                    AudioService* audio,
                                    SdlWindow* window,
                                    World* world)
    {
        if (audio != nullptr)
        {
            registry.RegisterCVar({
                .Name = "audio.volume",
                .Owner = "engine",
                .Type = CVarType::Double,
                .DefaultValue = 1.0,
                .CurrentValue = static_cast<double>(audio->GetMasterVolume()),
                .Flags = CVarFlags::Archive,
                .Help = "How loud everything is, over whatever mix the game "
                        "set up. 0 is silent, 1 is the game's own balance.",
                .Source = { "player settings" },
                .Min = 0.0,
                .Max = 1.0,
                .OnChange = [audio](const CVarChangeContext& ctx) {
                    audio->SetMasterVolume(static_cast<float>(std::get<double>(ctx.NewValue)));
                },
            });
            for (const BusSlider& slider : audio->BusSliders())
                RegisterBusVolume(registry, *audio, slider);
            registry.RegisterCVar({
                .Name = "audio.room_strength",
                .Owner = "engine",
                .Type = CVarType::Double,
                .DefaultValue = 1.0,
                .CurrentValue = 1.0,
                .Help = "How much rooms ring and echo, against what they were measured to. 0 turns it off.",
                .Source = { "audio" },
                .Min = 0.0,
                .Max = 4.0,
                .OnChange = [audio](const CVarChangeContext& ctx) {
                    audio->SetRoomStrength(static_cast<float>(std::get<double>(ctx.NewValue)));
                },
            });
            registry.RegisterCVar({
                .Name = "audio.mute_unfocused",
                .Owner = "engine",
                .Type = CVarType::Bool,
                .DefaultValue = false,
                .CurrentValue = false,
                .Flags = CVarFlags::Archive,
                .Help = "Silence everything while the game's window is not the one in use.",
                .Source = { "player settings" },
                .OnChange = [audio](const CVarChangeContext& ctx) {
                    audio->SetMuteUnfocused(std::get<bool>(ctx.NewValue));
                },
            });
        }

        if (world != nullptr)
        {
            registry.RegisterCVar({
                .Name = "input.look_sensitivity",
                .Owner = "engine",
                .Type = CVarType::Double,
                .DefaultValue = 1.0,
                .CurrentValue = 1.0,
                .Flags = CVarFlags::Archive,
                .Help = "How far the view turns for a given amount of mouse or "
                        "stick travel, over whatever the controls were authored "
                        "with. 1 is as authored.",
                .Source = { "player settings" },
                .Min = 0.01,
                .Max = 10.0,
                .OnChange = [world](const CVarChangeContext& ctx) {
                    LookSensitivity& sensitivity = world->EnsureResource<LookSensitivity>();
                    sensitivity.Scale = static_cast<float>(std::get<double>(ctx.NewValue));
                },
            });

            registry.RegisterCVar({
                .Name = "camera.shake.scale",
                .Owner = "engine",
                .Type = CVarType::Double,
                .DefaultValue = 1.0,
                .CurrentValue = 1.0,
                .Flags = CVarFlags::Archive,
                .Help = "How strongly the view shakes. 0 never moves it, 1 is as the game authored.",
                .Source = { "player settings" },
                .Min = 0.0,
                .Max = 1.0,
                .OnChange = WritesSetting<CameraShakeState>(world, &CameraShakeSettings::Scale),
            });
            registry.RegisterCVar({
                .Name = "camera.shake.max_angle",
                .Owner = "engine",
                .Type = CVarType::Double,
                .DefaultValue = static_cast<double>(CameraShakeSettings{}.MaxAngle),
                .CurrentValue = static_cast<double>(CameraShakeSettings{}.MaxAngle),
                .Help = "The most every shake together may turn the view about any one axis, in degrees.",
                .Min = 0.0,
                .Max = 45.0,
                .OnChange = WritesSetting<CameraShakeState>(world, &CameraShakeSettings::MaxAngle),
            });
            registry.RegisterCVar({
                .Name = "camera.shake.max_offset",
                .Owner = "engine",
                .Type = CVarType::Double,
                .DefaultValue = static_cast<double>(CameraShakeSettings{}.MaxOffset),
                .CurrentValue = static_cast<double>(CameraShakeSettings{}.MaxOffset),
                .Help = "The most every shake together may move the view along any one axis, in metres.",
                .Min = 0.0,
                .Max = 2.0,
                .OnChange = WritesSetting<CameraShakeState>(world, &CameraShakeSettings::MaxOffset),
            });
            registry.RegisterCVar({
                .Name = "camera.fov_scale.intensity",
                .Owner = "engine",
                .Type = CVarType::Double,
                .DefaultValue = 1.0,
                .CurrentValue = 1.0,
                .Flags = CVarFlags::Archive,
                .Help = "How much the game may narrow or widen the view for effect. 0 keeps it as set, "
                        "1 is as the game authored.",
                .Source = { "player settings" },
                .Min = 0.0,
                .Max = 1.0,
                .OnChange = WritesSetting<CameraFovScaleState>(world, &CameraFovScaleSettings::Intensity),
            });
            registry.RegisterCVar({
                .Name = "camera.bob.scale",
                .Owner = "engine",
                .Type = CVarType::Double,
                .DefaultValue = 1.0,
                .CurrentValue = 1.0,
                .Flags = CVarFlags::Archive,
                .Help = "How much the view bobs with each step. 0 keeps it steady, 1 is as the game authored.",
                .Source = { "player settings" },
                .Min = 0.0,
                .Max = 1.0,
                .OnChange = WritesSetting<CameraBobState>(world, &CameraBobSettings::Scale),
            });
            registry.RegisterCVar({
                .Name = "camera.tilt.scale",
                .Owner = "engine",
                .Type = CVarType::Double,
                .DefaultValue = 1.0,
                .CurrentValue = 1.0,
                .Flags = CVarFlags::Archive,
                .Help = "How much the view leans into sideways movement. 0 keeps it level, 1 is as the game "
                        "authored.",
                .Source = { "player settings" },
                .Min = 0.0,
                .Max = 1.0,
                .OnChange = WritesSetting<CameraTiltState>(world, &CameraTiltSettings::Scale),
            });
            registry.RegisterCVar({
                .Name = "camera.righting.seconds",
                .Owner = "engine",
                .Type = CVarType::Double,
                .DefaultValue = static_cast<double>(CameraRightingSettings{}.Seconds),
                .CurrentValue = static_cast<double>(CameraRightingSettings{}.Seconds),
                .Flags = CVarFlags::Archive,
                .Help = "How long the view takes to come level after a link turns it over. 0 levels it at once.",
                .Source = { "player settings" },
                .Min = 0.0,
                .Max = 2.0,
                .OnChange = WritesSetting<CameraRightingState>(world, &CameraRightingSettings::Seconds),
            });
            registry.RegisterCVar({
                .Name = "render.reduced_flashing",
                .Owner = "engine",
                .Type = CVarType::Bool,
                .DefaultValue = false,
                .CurrentValue = false,
                .Flags = CVarFlags::Archive,
                .Help = "Takes the sudden pulse out of lights worn by bodies and the glow out of flashes on "
                        "meshes, slows both, and stills the sway of the view under a fluid.",
                .Source = { "player settings" },
                .OnChange = [world](const CVarChangeContext& ctx) {
                    if (AttachedLightState* state = world->TryGetResource<AttachedLightState>())
                        state->Settings.ReducedFlashing = std::get<bool>(ctx.NewValue);
                    if (MeshTints* tints = world->TryGetResource<MeshTints>())
                        tints->ReducedFlashing = std::get<bool>(ctx.NewValue);
                },
            });
        }

        if (window != nullptr)
        {
            const auto modeName = [](WindowMode mode) -> std::string {
                switch (mode)
                {
                case WindowMode::Windowed:             return "windowed";
                case WindowMode::Fullscreen:           return "fullscreen";
                case WindowMode::BorderlessFullscreen: return "borderless";
                }
                return "windowed";
            };

            registry.RegisterCVar({
                .Name = "window.mode",
                .Owner = "engine",
                .Type = CVarType::String,
                .DefaultValue = modeName(window->GetMode()),
                .CurrentValue = modeName(window->GetMode()),
                .Flags = CVarFlags::Archive,
                .Help = "windowed, fullscreen, or borderless.",
                .Source = { "player settings" },
                .Validator = [](const CVarValue& value) {
                    const std::string& name = std::get<std::string>(value);
                    if (name == "windowed" || name == "fullscreen" || name == "borderless")
                        return CVarValidationResult::Ok();
                    return CVarValidationResult::Reject(
                        "expected windowed, fullscreen, or borderless");
                },
                .OnChange = [window](const CVarChangeContext& ctx) {
                    const std::string& name = std::get<std::string>(ctx.NewValue);
                    if (name == "fullscreen")
                        window->SetMode(WindowMode::Fullscreen);
                    else if (name == "borderless")
                        window->SetMode(WindowMode::BorderlessFullscreen);
                    else
                        window->SetMode(WindowMode::Windowed);
                },
            });
        }
    }

    void RegisterHostCommands(ConsoleService& console,
                              std::function<void()> quitHandler)
    {
        console.SetQuitHandler(std::move(quitHandler));
    }

    void RegisterRenderCommands(ConsoleRegistry& registry,
                                DefaultRenderPipeline& pipeline)
    {
        registry.RegisterCommand({
            .Name = "render.shadow.invalidate",
            .Owner = "engine",
            .Usage = "render.shadow.invalidate",
            .Help = "Re-render every cached shadow slot.",
            .Callback = [&pipeline](ConsoleExecutionContext&,
                                    std::span<const std::string>) {
                pipeline.InvalidateShadows();
                ConsoleResult result;
                result.Info("shadow slots invalidated");
                return result;
            },
        });
        registry.RegisterCommand({
            .Name = "render.reflections.invalidate",
            .Owner = "engine",
            .Usage = "render.reflections.invalidate",
            .Help = "Picture every room again for the surfaces that reflect it.",
            .Callback = [&pipeline](ConsoleExecutionContext&,
                                    std::span<const std::string>) {
                pipeline.InvalidateReflections();
                ConsoleResult result;
                result.Info("reflections invalidated");
                return result;
            },
        });
    }

    void RegisterProfilingCVars(ConsoleRegistry& registry,
                                RenderProfileMode& pendingMode)
    {
        registry.RegisterCVar({
            .Name = "render.profile.mode",
            .Owner = "engine",
            .Type = CVarType::String,
            .DefaultValue = std::string{ "off" },
            .CurrentValue = std::string{ ToString(pendingMode) },
            .Flags = CVarFlags::Transient,
            .Help = "Renderer instrumentation: off, counters, gpu, or capture. "
                    "Applied at the next frame; each mode includes the ones below it.",
            .Source = { "renderer defaults" },
            .OnChange = [&pendingMode](const CVarChangeContext& ctx) {
                RenderProfileMode parsed = pendingMode;
                if (ParseRenderProfileMode(std::get<std::string>(ctx.NewValue), parsed))
                    pendingMode = parsed;
            },
        });

#ifdef SENCHA_ENABLE_RENDER_PROFILING
        registry.RegisterCVar({
            .Name = "render.debug.view",
            .Owner = "engine",
            .Type = CVarType::String,
            .DefaultValue = std::string{ "none" },
            .CurrentValue = std::string{ "none" },
            .Flags = CVarFlags::Transient | CVarFlags::Developer,
            .Help = "Development forward view: none, world_normals, normal_map, "
                    "normal_delta, diffuse, specular, emission, roughness, "
                    "light_complexity, shadow, shadow_raw, overdraw, "
                    "baked_direct, lightmap_texels, baked_ao, reflections, "
                    "or reflection_blur.",
            .Source = { "renderer defaults" },
            .EnumValues = {
                "none", "world_normals", "normal_map", "normal_delta",
                "diffuse", "specular", "emission", "roughness",
                "light_complexity", "shadow", "shadow_raw", "overdraw",
                "baked_direct", "lightmap_texels", "baked_ao",
                "reflections", "reflection_blur",
            },
        });
#endif
    }

#ifdef SENCHA_ENABLE_RENDER_PROFILING
    bool WriteRenderCapture(const RenderCapture& capture,
                            ConsoleRegistry& registry,
                            const std::string& path,
                            std::size_t* bytesWritten)
    {
        const bool csv = path.size() >= 4
            && path.compare(path.size() - 4, 4, ".csv") == 0;

        std::string payload;
        if (csv)
        {
            payload = capture.SerializeCsv();
        }
        else
        {
            std::vector<RenderCapture::MetadataPair> cvars;
            for (const CVarMetadata* cvar : registry.ListCVars())
            {
                std::string value;
                if (const auto* b = std::get_if<bool>(&cvar->CurrentValue))
                    value = *b ? "true" : "false";
                else if (const auto* i = std::get_if<std::int64_t>(&cvar->CurrentValue))
                    value = std::to_string(*i);
                else if (const auto* d = std::get_if<double>(&cvar->CurrentValue))
                    value = std::to_string(*d);
                else if (const auto* s = std::get_if<std::string>(&cvar->CurrentValue))
                    value = *s;
                cvars.emplace_back(cvar->Name, std::move(value));
            }
            payload = capture.SerializeJson(cvars);
        }

        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        if (!file.is_open() || !(file << payload))
            return false;
        if (bytesWritten != nullptr)
            *bytesWritten = payload.size();
        return true;
    }

    void RegisterCaptureCommands(ConsoleRegistry& registry,
                                 RenderCapture& capture,
                                 const RenderProfileMode& pendingMode,
                                 std::string& captureOutput)
    {
        registry.RegisterCommand({
            .Name = "render.capture.start",
            .Owner = "engine",
            .Usage = "render.capture.start [frames]",
            .Help = "Begin buffering per-frame render records (requires "
                    "render.profile.mode capture). Zero or no count runs until "
                    "stop or the ring capacity.",
            .Callback = [&capture, &pendingMode](ConsoleExecutionContext&,
                                                 std::span<const std::string> args) {
                ConsoleResult result;
                if (pendingMode < RenderProfileMode::Capture)
                {
                    result.Status = ConsoleStatus::InvalidArguments;
                    result.Error("requires render.profile.mode capture");
                    return result;
                }
                std::size_t frames = 0;
                if (!args.empty())
                {
                    const std::string& text = args.front();
                    const auto parsed = std::from_chars(
                        text.data(), text.data() + text.size(), frames);
                    if (parsed.ec != std::errc{})
                    {
                        result.Status = ConsoleStatus::InvalidArguments;
                        result.Error("frame count must be a non-negative integer");
                        return result;
                    }
                }
                capture.Start(frames);
                result.Info(frames == 0
                    ? std::string("capture recording until stop")
                    : "capture recording " + std::to_string(frames) + " frames");
                return result;
            },
        });

        registry.RegisterCommand({
            .Name = "render.capture.stop",
            .Owner = "engine",
            .Usage = "render.capture.stop",
            .Help = "Stop buffering render records.",
            .Callback = [&capture](ConsoleExecutionContext&,
                                   std::span<const std::string>) {
                capture.Stop();
                ConsoleResult result;
                result.Info("capture stopped with "
                            + std::to_string(capture.Size()) + " frames buffered");
                return result;
            },
        });

        registry.RegisterCommand({
            .Name = "render.capture.write",
            .Owner = "engine",
            .Usage = "render.capture.write <path>",
            .Help = "Serialize the buffered records: CSV when the path ends in "
                    ".csv, else a schema-versioned JSON envelope with a cvar "
                    "snapshot.",
            .Callback = [&capture](ConsoleExecutionContext& ctx,
                                   std::span<const std::string> args) {
                ConsoleResult result;
                if (args.size() != 1)
                {
                    result.Status = ConsoleStatus::InvalidArguments;
                    result.Error("expected exactly one path argument");
                    return result;
                }
                const std::string& path = args.front();
                std::size_t bytes = 0;
                if (!WriteRenderCapture(capture, ctx.Registry, path, &bytes))
                {
                    result.Status = ConsoleStatus::InvalidArguments;
                    result.Error("failed to write '" + path + "'");
                    return result;
                }
                result.Info("wrote " + std::to_string(capture.Size()) + " frames ("
                            + std::to_string(bytes) + " bytes) to " + path);
                return result;
            },
        });

        registry.RegisterCVar({
            .Name = "render.capture.output",
            .Owner = "engine",
            .Type = CVarType::String,
            .DefaultValue = std::string{},
            .CurrentValue = std::string{},
            .Flags = CVarFlags::Transient,
            .Help = "When non-empty (with render.profile.mode capture), per-frame "
                    "records are written at shutdown: CSV if the path ends in .csv, "
                    "else a schema-versioned JSON envelope with a cvar snapshot.",
            .Source = { "renderer defaults" },
            .OnChange = [&captureOutput](const CVarChangeContext& ctx) {
                captureOutput = std::get<std::string>(ctx.NewValue);
            },
        });
    }
#endif

    std::uint32_t ReadReflectionFacesPerFrame(const ConsoleRegistry* registry)
    {
        const double value = ReadCVarDouble(registry, "render.reflections.faces_per_frame", 1.0);
        return std::isnan(value) ? 1u : static_cast<std::uint32_t>(std::clamp(value, 0.0, double{ kReflectionCubeFaces }));
    }

    ShadowResidencyBudgets ReadShadowResidencyBudgets(const ConsoleRegistry* registry)
    {
        const auto readDouble = [registry](std::string_view name, float fallback)
        {
            if (registry == nullptr)
                return fallback;
            const CVarMetadata* metadata = registry->FindCVar(name);
            if (metadata == nullptr)
                return fallback;
            const double* value = std::get_if<double>(&metadata->CurrentValue);
            return value != nullptr ? static_cast<float>(*value) : fallback;
        };

        ShadowResidencyBudgets budgets;
        budgets.MaxSlots = static_cast<std::uint32_t>(std::clamp(
            readDouble("render.shadow.max_spot", static_cast<float>(kMaxSpotShadows)),
            0.0f, static_cast<float>(kMaxSpotShadows)));
        budgets.MaxPointSlots = static_cast<std::uint32_t>(std::clamp(
            readDouble("render.shadow.max_point", static_cast<float>(kMaxPointShadows)),
            0.0f, static_cast<float>(kMaxPointShadows)));
        budgets.MaxViewsPerFrame = static_cast<std::uint32_t>(std::max(
            readDouble("render.shadow.max_views_per_frame", 12.0f), 0.0f));
        budgets.MinInvalidatedViewsPerFrame = static_cast<std::uint32_t>(std::max(
            readDouble("render.shadow.min_invalidated_views_per_frame", 1.0f), 0.0f));
        return budgets;
    }

    ConsoleResult ApplyConfigAssignments(ConsoleService& console,
                                         const EngineConsoleConfig& config)
    {
        return console.ApplyAssignments(config.CVars, { .Description = "engine config" });
    }
}
