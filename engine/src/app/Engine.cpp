#include "NetContentPhases.h"
#include "RenderProfilingStores.h"

#ifdef SENCHA_ENABLE_UI
#include <render/feature/UiRenderFeature.h>
#include <render/feature/UiTextureRenderFeature.h>
#include <app/AbilityHeldPoints.h>
#include <app/EngineVocabulary.h>
#include <perception/PerceptionSystem.h>
#include <app/PauseMenu.h>
#include <app/ShellVerbs.h>
#include <authored/VerbBindingData.h>
#include <authored/WorldVocabulary.h>
#include <effects/EffectLifetimeSystem.h>
#include <logic/EffectReactionSystem.h>
#include <logic/ResponsesSystem.h>
#include <logic/SensorEventSystem.h>
#include <logic/graph/LogicGraphSystem.h>
#include <movement/FootfallSystem.h>
#include <abilities/AbilityKit.h>
#include <abilities/AbilityPresentationSystem.h>
#include <anatomy/PoseGoalSystem.h>
#include <anatomy/PosedHitBodySystem.h>
#include <anim/AnimFactProviders.h>
#include <physics/PhysicsStepSystem.h>
#include <fluid/FluidSolidMeshSystem.h>
#include <fluid/FluidSolidSystem.h>
#include <line/ContactLineSystem.h>
#include <projectile/ProjectileSystem.h>
#include <effects/AttributeResolveSystem.h>
#include <anim/AnimationRegistration.h>
#include <controller/LookAnimFacts.h>
#include <movement/MovementAnimFacts.h>
#include <participant/ParticipantLifecycle.h>
#include <world/SimulationAuthority.h>
#include <world/SimulationTimeline.h>
#include <world/identity/PersistentEntityIndex.h>
#include <core/assets/AssetLease.h>
#include <ui/UiService.h>
#endif
#include <app/ContentCommands.h>
#include <app/DecalMarkCommands.h>
#include <app/Engine.h>
#include <attach/Attachment.h>
#include <render/MeshOverrideSystem.h>
#include <render/PresentationLifetimeSystem.h>
#include <particles/ParticleSystem.h>
#include <app/PlayRecorder.h>
#include <app/PlayRecordingCommands.h>
#include <app/PresentationSettingsSystem.h>
#include <render/EngineMaterialShaders.h>
#include <render/decal_marks/DecalMarkCVars.h>
#include <render/post/EnginePostEffects.h>

#include <app/EngineVocabularyBindings.h>
#include <save/EngineSaveSections.h>
#include <equipment/EquipmentKit.h>
#include <equipment/EquipmentLayout.h>
#include <equipment/EquipmentSystem.h>
#include <equipment/EquipmentVocabulary.h>
#include <inventory/InventoryKit.h>
#include <inventory/ItemDefinition.h>
#include <inventory/InventorySystem.h>
#include <inventory/InventoryVocabulary.h>
#include <pawn/PawnKit.h>
#include <logic/CounterVocabulary.h>
#include <save/SavedGameVocabulary.h>

#include <app/SessionParticipantDiagnostics.h>
#include <app/EngineConsoleBuiltins.h>
#include <app/SenchaSdkVersion.h>
#include <app/PauseInputSystem.h>
#include <input/InputActionResolveSystem.h>
#include <input/InputContextSet.h>
#include <input/InputRegistration.h>
#include <core/console/CVarArchive.h>
#include <core/console/ConsoleTranscript.h>
#include <net/NetConsoleCommands.h>
#include <app/Game.h>
#include <app/GameDataAssets.h>
#include <app/LevelCommands.h>
#include <app/LogicGraphCommands.h>
#include <app/ActorReadoutCommands.h>
#include <app/VocabularyCommands.h>
#include <audio/AudioService.h>
#include <audio/AudioSystem.h>
#include <navigation/NavAgentSystem.h>
#include <navigation/NavigationSystem.h>
#include <physics/PhysicsRegistration.h>
#include <physics/PhysicsStepSystem.h>
#include <audio/CaptionRuntime.h>
#include <audio/CaptionSystem.h>
#include <carry/BodyCarrySystem.h>
#include <core/console/ConsoleService.h>
#include <core/logging/ConsoleLogSink.h>
#include <core/logging/FileLogSink.h>
#include <core/logging/LogHistory.h>
#include <debug/DebugService.h>
#include <debug/DebugUiScale.h>
#include <debug/GravityFrameLines.h>
#include <debug/PhysicsBodyLines.h>
#include <jobs/AsyncTaskQueue.h>
#include <jobs/JobSystem.h>
#include <prediction/GroundHistorySystem.h>
#include <prediction/PawnStateReplay.h>
#include <runtime/FrameDriver.h>
#include <runtime/spawn/GainedMemberSpawns.h>
#include <runtime/spawn/HeldSceneSpawns.h>
#include <runtime/spawn/NetPrefabSpawner.h>
#include <runtime/spawn/SceneSpawnService.h>
#include <seat/SeatRegistration.h>
#include <seat/SeatSystem.h>
#include <spatial/acoustic/AcousticLinkSystem.h>
#include <spatial/acoustic/AcousticVolumeSystem.h>
#include <spatial/acoustic/SoundBlockerSystem.h>
#include <spline/SplineFollowSystem.h>
#include <world/ComponentRegistrar.h>
#include <world/RuntimeComponentSchema.h>
#include <world/RuntimeWorld.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/serialization/SceneSerializer.h>
#include <app/FluidDisturbanceSystem.h>
#include <app/FootfallCueSystem.h>
#include <app/FluidViewSystem.h>
#include <app/JointBreakSystem.h>
#include <app/LinkTraversalSystem.h>
#include <movement/DilatedCharacterStepSystem.h>
#include <physics/CharacterControllerSystem.h>
#include <physics/SensorOverlapSystem.h>
#include <zone/ResolvedLinksSystem.h>
#include <zone_rules/EngineZoneRules.h>

#include <graphics/vulkan/GraphicsServices.h>
#include <graphics/vulkan/VulkanDebugLabels.h>

#ifdef SENCHA_ENABLE_DEBUG_UI
#include <debug/ConsolePanel.h>
#include <debug/DebugWindowFile.h>
#include <debug/ImGuiDebugOverlay.h>
#include <debug/NavAgentPanel.h>
#include <debug/NavigationPanel.h>
#include <debug/NetStatsPanel.h>
#include <debug/PerceptionPanel.h>
#include <debug/TimingPanel.h>
#ifdef SENCHA_ENABLE_RENDER_PROFILING
#include <debug/RenderStatsPanel.h>
#endif
#endif

#include <input/SdlGamepadCapture.h>
#include <platform/PlatformServices.h>
#include <platform/SdlWindow.h>
#include <platform/SdlWindowService.h>

#include <SDL3/SDL.h>

#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
    // Without physics heads and hands still follow their goals, and no foot finds ground.
    void RegisterPoseGoals(EngineSchedule& systems, PhysicsStepSystem* physics, JobSystem& jobs,
                           ConsoleRegistry& console, Logger& log)
    {
        PoseGoalSystem::Services services{ .Jobs = &jobs, .Console = &console, .Log = &log };
        if (physics != nullptr)
        {
            services.Physics = &physics->GetSimulation();
            services.Openings = physics->GetCharacterMovers().LocalCollision();
        }
        systems.Register<PoseGoalSystem>(services);
    }

    // A window presents what this process simulates: poses, attachments and
    // presentation systems exist only then.
    bool PresentsAWindow(const EngineConfig& config)
    {
        return config.Window.GraphicsApi != WindowGraphicsApi::None;
    }

    // A window can have the debug overlay in it, which closes on Back.
    bool ReadsBackAction(const EngineConfig& config)
    {
        return config.Runtime.ApplicationShell || PresentsAWindow(config);
    }

    // Where the game registered movement.
    void RegisterFootfallCues(EngineSchedule& systems, VerbDispatcher& verbs)
    {
        if (!systems.Has<FootfallSystem>())
            return;
        systems.Register<FootfallCueSystem>(verbs);
        systems.After<FootfallCueSystem, FootfallSystem>();
    }

    // Where this host presents abilities.
    void LetAbilityCuesFindSurfaces(EngineSchedule& systems, const PhysicsWorld& physics)
    {
        if (AbilityPresentationSystem* presenter = systems.Get<AbilityPresentationSystem>())
            presenter->SetPhysics(&physics);
    }

    // Without it `aim.start` is the aim's origin, whatever lies between that and the actor.
    void LetAbilitiesHoldThroughOpenings(EngineSchedule& systems, const LocalCollisionSets* sets)
    {
        if (AbilitySystem* abilities = systems.Get<AbilitySystem>())
            abilities->SetFindHeldPoint(FindHeldPointsPastOpenings(sets));
    }

    // Where the game registered navigation agents.
    void LetAgentsSayTheyArrived(EngineSchedule& systems, AuthoredEventDispatcher& events)
    {
        if (NavAgentSystem* agents = systems.Get<NavAgentSystem>())
            agents->SetEvents(&events);
    }

    void RequireWholeKit(bool vocabulary, bool systems, std::string_view kit, std::string_view install,
                         std::string_view registerSystems, std::vector<std::string>& errors)
    {
        if (vocabulary && !systems)
            errors.push_back(std::format("{} is installed without its systems: call {} from OnRegisterSystems", kit,
                                         registerSystems));
        else if (systems && !vocabulary)
            errors.push_back(std::format("{} systems are registered without its vocabulary: call {} from "
                                         "OnRegisterVocabulary",
                                         kit, install));
    }

    void RequirePawnKit(const World& world, const EngineSchedule& schedule, std::vector<std::string>& errors)
    {
        if (!world.HasResource<PawnKitAdded>())
            return;
        RequireWholeKit(true, schedule.Has<PawnSettlementSystem>(), "the pawn kit", "", "RegisterPawnSystems", errors);
        if (!HasPawnVocabulary(world))
            errors.push_back("the pawn kit is added without its vocabulary: call InstallPawnVocabulary from "
                             "OnRegisterVocabulary");
    }

    std::vector<std::string> KitInstallationErrors(const World& world, const EngineSchedule& schedule)
    {
        std::vector<std::string> errors;
        RequireWholeKit(world.HasResource<ItemRegistry>(), schedule.Has<InventorySystem>(), "inventory",
                        "InstallInventoryVocabulary", "RegisterInventorySystems", errors);
        RequireWholeKit(world.HasResource<EquipmentLayoutRegistry>(), schedule.Has<EquipmentSystem>(), "equipment",
                        "InstallEquipmentVocabulary", "RegisterEquipmentSystems", errors);
        if (schedule.Has<EquipmentSystem>() && !schedule.Has<InventorySystem>())
            errors.push_back("equipment is built on inventory, whose systems are not registered: register both "
                             "through RegisterEquipmentSystems");
        if (world.HasResource<EquipmentLayoutRegistry>() && !HoldsEquipmentMoveAdmission(world))
            errors.push_back("equipment cannot take part in moving an entry: another layer's ItemMoveAdmission "
                             "holds the one place for it");
        RequirePawnKit(world, schedule, errors);
        return errors;
    }
}

namespace
{
    // <root>/<application>/<folder>/<application>[-server]-<stamp>. Its folder is empty where no root is set.
    FileSeries FilesOfApplication(const EngineConfig& config, const char* folder)
    {
        const std::string application = ApplicationFolderName(config.App);
        FileSeries files{ .Name = config.Runtime.HasLocalPlayer ? application : application + "-server" };
        if (!config.Debug.LogRoot.empty())
            files.Directory = std::filesystem::path(config.Debug.LogRoot) / application / folder;
        return files;
    }

    void AddLogFile(LoggingProvider& logging, const EngineConfig& config)
    {
        FileSeries files = FilesOfApplication(config, "logs");
        const Logger& log = logging.GetLogger<Engine>();
        std::string error;
        std::unique_ptr<FileLogSink> file = FileLogSink::Open(
            { .Directory = std::move(files.Directory), .Name = std::move(files.Name) }, error);
        if (file == nullptr)
        {
            log.Warn("no log file this run: {}", error);
            return;
        }
        const std::string path = file->File().string();
        logging.AddSink(std::move(file));
        log.Info("logging to '{}'", path);
    }

    const LogHistory& AddLogSinks(LoggingProvider& logging, const EngineConfig& config)
    {
        logging.SetMinLevel(config.Debug.MinLogLevel);
        if (config.Debug.ConsoleLogging)
            logging.AddSink<ConsoleLogSink>();
        const LogHistory& history = logging.AddSink<LogHistory>();
        if (!config.Debug.LogRoot.empty())
            AddLogFile(logging, config);
        return history;
    }

    // Nothing in a game without physics.
    LinkTraversalSystem::Services TraversalOfPhysics(PhysicsStepSystem* physics, SeatSystem* seats,
                                                     BodyCarrySystem* carry)
    {
        LinkTraversalSystem::Services services;
        if (physics == nullptr)
            return services;
        services.Movers = &physics->GetCharacterMovers();
        services.Physics = &physics->GetSimulation();
        services.Bodies = &physics->GetRigidBodies();
        services.AtApertures = &physics->GetBodiesAtApertures();
        services.Seats = seats;
        services.Carry = carry;
        return services;
    }

#ifdef SENCHA_ENABLE_UI
    std::unique_ptr<UiService> CreateUiServiceForPrimaryWindow(LoggingProvider& logging, RuntimeAssets& assets,
                                                               PlatformServices* platform)
    {
        SDL_Window* window = nullptr;
        WindowTextInput* textInput = nullptr;
        if (platform != nullptr)
        {
            window = platform->Windows.GetNativeHandle(platform->Windows.GetPrimaryWindowId());
            textInput = &platform->TextInput;
        }
        return std::make_unique<UiService>(logging, assets.Assets, assets.UiPackages, assets.Fonts,
                                           assets.Textures.get(), window, textInput);
    }
#endif
}

Engine::Engine(EngineConfig engineConfig)
    : Configuration(std::move(engineConfig))
{
#ifdef SENCHA_ENABLE_RENDER_PROFILING
    ProfilingStores = std::make_unique<RenderProfilingStores>();
#endif
}

Engine::~Engine()
{
    Shutdown();
}

bool Engine::Initialize()
{
    if (Initialized)
        return true;

    LoggingProvider& logging = LoggingState;
    const LogHistory& history = AddLogSinks(logging, Configuration);
    logging.GetLogger<Engine>().Info("this is {}, on {}", DescribeApplication(Configuration.App),
                                     DescribeApplication({ .Name = "Sencha",
                                                           .Version = SENCHA_SDK_VERSION_STRING,
                                                           .Build = SENCHA_ENGINE_BUILD }));
    DebugState = std::make_unique<DebugService>(logging, history);
    ConsoleState = std::make_unique<ConsoleService>();
    RegisterEngineConsoleBuiltins(*ConsoleState, *DebugState);
    RegisterNetConsoleCommands(ConsoleState->Registry(), *this);
    if (Configuration.Console.OpenOnStart)
        DebugState->Open();
    EngineSystems.Register<DefaultRenderPipeline>(
        &LoggingState, &ConsoleState->Registry());
    EngineConsoleBuiltins::RegisterRenderCommands(
        ConsoleState->Registry(), *EngineSystems.Get<DefaultRenderPipeline>());
    EngineSystems.Get<DefaultRenderPipeline>()->SetInstrumentation(
        &InstrumentationBundle);
    EngineSystems.Get<DefaultRenderPipeline>()->SetPostEffectCatalog(&PostEffectTypes);
    if (PresentsAWindow(Configuration))
    {
        EngineSystems.Register<MeshOverrideSystem>();
        EngineSystems.Register<PresentationLifetimeSystem>();
    }
    else
    {
        // Nobody is listening either. Mixing still runs, as on a machine whose device failed to open.
        Configuration.Audio.EnablePlayback = false;
    }

    AudioState = std::make_unique<AudioService>(logging, Configuration.Audio);
    EngineSystems.Register<AudioSystem>(AudioState.get());

    CaptionState = std::make_unique<CaptionRuntime>(logging, Configuration.Captions);
    EngineSystems.Register<CaptionSystem>(CaptionState.get(), AudioState.get());
    auto failInitialize = [this]() {
        CandidateEvaluatorState.reset();
        EngineSystems.Shutdown();
        NetState.reset();
        FrameDriverInstance.reset();
        TaskQueueInstance.reset();
        FramePoolInstance.reset();
        GainedSpawnState.reset();
        SpawnServiceState.reset();
        RuntimeWorldState.reset();
        GraphicsState.reset();
        GamepadCaptureState.reset();
        PlatformState.reset();
        CaptionState.reset();
        AudioState.reset();
        ConsoleState.reset();
        DebugState.reset();
        LoggingState.RemoveSinks();
        FramePhasesRegistered = false;
        Running = false;
        return false;
    };

    RuntimeLoop.SetResizeSettleSeconds(Configuration.Runtime.ResizeSettleSeconds);
    RuntimeLoop.GetSimulationClock().SetFixedTickRate(Configuration.Runtime.FixedTickRate);
    RuntimeLoop.SetMaxFixedTicksPerFrame(
        static_cast<uint32_t>(Configuration.Runtime.MaxFixedTicksPerFrame));
    RuntimeLoop.SetMaxFrameWallDeltaSeconds(Configuration.Runtime.MaxFrameWallDeltaSeconds);

    TaskQueueInstance = std::make_unique<AsyncTaskQueue>(
        static_cast<uint32_t>(Configuration.Runtime.AsyncTaskThreadCount));

    const int configuredWorkers = Configuration.Runtime.JobWorkerCount;
    FramePoolInstance = std::make_unique<JobSystem>(
        configuredWorkers < 0 ? JobSystem::DefaultWorkerCount()
                              : static_cast<uint32_t>(configuredWorkers));
    EngineSystems.Get<DefaultRenderPipeline>()->SetJobs(FramePoolInstance.get());

    // Headless: no platform, no graphics, but a real frame loop. The driver is
    // renderer-agnostic, so a host with nothing to draw into still steps ticks,
    // drains async commits, and runs its schedule. Nothing here blocks on a
    // display, so whether this spins a core is entirely down to the frame
    // target the host configured; the app sets one for a dedicated host, and a
    // target of zero (the engine default, and what the tests want) runs the
    // loop as fast as it can.
    if (!PresentsAWindow(Configuration))
    {
        FrameDriverInstance = std::make_unique<FrameDriver>(RuntimeLoop);
        FrameDriverInstance->SetTargetFps(Configuration.Runtime.TargetFps);
        FrameDriverInstance->SetShouldExit([this] {
            if (!Running)
                return true;
            // A signal the process host caught. Ownership sits there because
            // signals belong to the process, not to any one engine in it; this
            // only reads what it was handed.
            if (Configuration.Runtime.HostExitFlag != nullptr
                && *Configuration.Runtime.HostExitFlag != 0)
            {
                return true;
            }
            return ExitAfterFrames != 0
                && RuntimeLoop.GetCurrentFrame().WallTime.FrameIndex >= ExitAfterFrames;
        });
        if (Configuration.Console.CommandFd >= 0)
            CommandFeed = std::make_unique<ConsoleLineFeed>(Configuration.Console.CommandFd);
        Initialized = true;
        return true;
    }

    PlatformState = std::make_unique<PlatformServices>(logging);
    // Gamepads are optional hardware: a system with no pad subsystem still
    // runs, it just never reports one.
    GamepadCaptureState = std::make_unique<SdlGamepadCapture>();
    if (!GamepadCaptureState->IsAvailable())
        logging.GetLogger<Engine>().Info("gamepad subsystem unavailable; pads will not be read");

    if (Configuration.Window.Title.empty())
        Configuration.Window.Title = Configuration.App.Name;
    SdlWindow* window = PlatformState->CreatePrimaryWindow(Configuration.Window);
    if (window == nullptr || !window->IsValid())
    {
        LoggingState.GetLogger<Engine>().Error("Failed to create Vulkan window.");
        return failInitialize();
    }

    if (Configuration.Window.GraphicsApi != WindowGraphicsApi::Vulkan)
    {
        LoggingState.GetLogger<Engine>().Error("Unsupported graphics API in EngineConfig.");
        return failInitialize();
    }

    auto& windows = PlatformState->Windows;
    GraphicsState = std::make_unique<GraphicsServices>(logging, Configuration, *window, windows);
    if (!GraphicsState->IsValid())
    {
        LoggingState.GetLogger<Engine>().Error("Failed to initialize Vulkan engine services.");
        return failInitialize();
    }
    // Before any feature is added, so every feature Setup sees the bundle.
    GraphicsState->MainRenderer.SetInstrumentation(&InstrumentationBundle);

    // Registered here rather than with the other render commands, which run
    // before graphics exist. Kept out of the module-facing headers on purpose:
    // a screenshot is a dev facility and not worth an ABI fingerprint change,
    // which would reject every game module built against the old one.
    ConsoleState->Registry().RegisterCommand({
        .Name = "render.screenshot",
        .Owner = "engine",
        .Usage = "render.screenshot <path.png> [frame]",
        .Help = "Write a rendered frame to a PNG. With a frame number, waits "
                "until the renderer has drawn that many -- the first frames of "
                "a run are a window appearing and assets still arriving, so an "
                "unattended capture should name a frame the scene has settled "
                "by. Unavailable when the surface offers no readback usage.",
        .Callback = [this](ConsoleExecutionContext&,
                           std::span<const std::string> args) {
            ConsoleResult result;
            if (args.empty() || args.size() > 2)
            {
                result.Status = ConsoleStatus::InvalidArguments;
                result.Error("expected <path.png> [frame]");
                return result;
            }
            std::uint64_t atFrame = 0;
            if (args.size() == 2)
            {
                try
                {
                    atFrame = static_cast<std::uint64_t>(std::stoull(args[1]));
                }
                catch (const std::exception&)
                {
                    result.Status = ConsoleStatus::InvalidArguments;
                    result.Error("frame must be a non-negative integer");
                    return result;
                }
            }
            if (!GraphicsState->MainRenderer.CaptureFrame(args[0], atFrame))
            {
                result.Status = ConsoleStatus::ExecutionFailed;
                result.Error("this surface does not support reading frames back");
                return result;
            }
            result.Info(std::format("capture armed for frame {} -> {}", atFrame, args[0]));
            return result;
        },
    });
#ifdef SENCHA_ENABLE_RENDER_PROFILING
    // A zero timestampPeriod means the device cannot timestamp; the pool
    // stays permanently inert and Gpu mode degrades to Counters behavior.
    ProfilingStores->GpuTimestamps = std::make_unique<GpuTimestampPool>();
    ProfilingStores->GpuTimestamps->Configure(
        GraphicsState->Device.GetDevice(),
        GraphicsState->PhysicalDevice.GetProperties().limits.timestampPeriod,
        GraphicsState->Frames.GetFramesInFlight());
    VulkanDebugLabels::Load(GraphicsState->Instance.GetInstance());
    PublishCaptureEnvironment();
#endif

    RuntimeLoop.SetSurfaceExtent(window->GetExtent());
    FrameDriverInstance = std::make_unique<FrameDriver>(RuntimeLoop);
    FrameDriverInstance->SetTargetFps(Configuration.Runtime.TargetFps);
    FrameDriverInstance->SetShouldExit([this] {
        if (!Running)
            return true;
        return ExitAfterFrames != 0
            && RuntimeLoop.GetCurrentFrame().WallTime.FrameIndex >= ExitAfterFrames;
    });

    Initialized = true;
    return true;
}

bool Engine::RunScopeReleased() const
{
    bool released = !ContentState.has_value() && !LevelState.has_value() && !LevelChangeState.has_value()
        && !SavedGameState.has_value()
        && VocabularyBindings == nullptr && ResumeOperation == nullptr
        && QuitOperation == nullptr;
#ifdef SENCHA_ENABLE_UI
    released = released && PauseMenuState == nullptr && UiState == nullptr
        && SettingsStore == nullptr && !ShellSurface.IsValid();
#endif
    return released;
}

void Engine::Shutdown()
{
    if (!Initialized)
        return;
    assert(RunScopeReleased() && "Engine::Shutdown: Run returned with its run scope alive");

    // Systems may retain references into the simulation. Shut them down while
    // the unified world and backend services are still alive, then join task
    // lanes before destroying the entity world they may have targeted.
    EngineSystems.Shutdown();
    // After the systems that hold them, before the World they read.
    GameServicesState.reset();
    CandidateEvaluatorState.reset();
    GainedSpawnState.reset();
    EventDispatcherState.reset();
    QueryDispatcherState.reset();
    VerbDispatcherState.reset();
    // Before the frame driver: the net phases hold a pointer to this, and a
    // session outliving the loop that pumps it is a session nothing drains.
    // The goodbye is what turns this quit into an immediate leave on the other
    // end instead of a peer that lingers until its timeout.
    if (NetState != nullptr)
        NetState->Disconnect("quit");
    NetState.reset();
    FrameDriverInstance.reset();
    TaskQueueInstance.reset();
    FramePoolInstance.reset();
    // Before the world they borrow, and before the asset system whose scenes
    // the prefab spawner holds resident.
    NetPrefabState.reset();
    SpawnServiceState.reset();
    RuntimeWorldState.reset();
#ifdef SENCHA_ENABLE_DEBUG_UI
    // The renderer owns the feature; only the borrowed view is cleared here.
    DebugOverlayBack.Reset();
    DebugOverlayFeature = nullptr;
    SavedDebugWindows.reset();
    PendingDebugPanels.clear();
#endif
#ifdef SENCHA_ENABLE_RENDER_PROFILING
    // Query pools die before the device they were created from. ~Renderer
    // has already waited for device idle by the time GraphicsState resets,
    // but the pools are engine members, so their teardown is explicit.
    if (ProfilingStores->GpuTimestamps != nullptr && GraphicsState != nullptr
        && GraphicsState->Device.GetDevice() != VK_NULL_HANDLE)
    {
        GraphicsState->WaitIdle();
        ProfilingStores->GpuTimestamps->Destroy();
    }
    ProfilingStores->GpuTimestamps.reset();
    InstrumentationBundle = RenderInstrumentation{};
    ActiveProfileMode = RenderProfileMode::Off;
    PendingProfileMode = RenderProfileMode::Off;
#endif
    GraphicsState.reset();
    GamepadCaptureState.reset();
    PlatformState.reset();
    CaptionState.reset();
    AudioState.reset();
    ConsoleState.reset();
    DebugState.reset();
    LoggingState.RemoveSinks();
    FramePhasesRegistered = false;
    Initialized = false;
    Running = false;
}

DebugService& Engine::Debug()
{
    assert(DebugState && "Engine::Debug: valid only between Initialize and Shutdown");
    return *DebugState;
}

const DebugService& Engine::Debug() const
{
    assert(DebugState && "Engine::Debug: valid only between Initialize and Shutdown");
    return *DebugState;
}

AudioService& Engine::Audio()
{
    assert(AudioState && "Engine::Audio: valid only between Initialize and Shutdown");
    return *AudioState;
}

const AudioService& Engine::Audio() const
{
    assert(AudioState && "Engine::Audio: valid only between Initialize and Shutdown");
    return *AudioState;
}

CaptionRuntime& Engine::Captions()
{
    assert(CaptionState && "Engine::Captions: valid only between Initialize and Shutdown");
    return *CaptionState;
}

const CaptionRuntime& Engine::Captions() const
{
    assert(CaptionState && "Engine::Captions: valid only between Initialize and Shutdown");
    return *CaptionState;
}

ConsoleService& Engine::Console()
{
    assert(ConsoleState && "Engine::Console: valid only between Initialize and Shutdown");
    return *ConsoleState;
}

const ConsoleService& Engine::Console() const
{
    assert(ConsoleState && "Engine::Console: valid only between Initialize and Shutdown");
    return *ConsoleState;
}

RuntimeWorld& Engine::World()
{
    assert(RuntimeWorldState
           && "Engine::World: valid after runtime schema sealing and before Shutdown");
    return *RuntimeWorldState;
}

const RuntimeWorld& Engine::World() const
{
    assert(RuntimeWorldState
           && "Engine::World: valid after runtime schema sealing and before Shutdown");
    return *RuntimeWorldState;
}

NetPrefabSpawner& Engine::NetPrefabs()
{
    assert(NetPrefabState && "Engine::NetPrefabs before Engine::Run");
    return *NetPrefabState;
}

SceneSpawnService& Engine::Spawns()
{
    assert(SpawnServiceState
           && "Engine::Spawns: valid over the same span as Engine::World");
    return *SpawnServiceState;
}

LoadedLevel& Engine::Level()
{
    assert(LevelState.has_value()
           && "Engine::Level: valid from just before OnStart to just after OnShutdown");
    return *LevelState;
}

const LoadedLevel& Engine::Level() const
{
    assert(LevelState.has_value()
           && "Engine::Level: valid from just before OnStart to just after OnShutdown");
    return *LevelState;
}

GameServices& Engine::Services()
{
    assert(GameServicesState.has_value() && "Engine::Services: valid from just before OnStart to just after OnShutdown");
    return *GameServicesState;
}

SavedGames& Engine::Saves()
{
    assert(SavedGameState.has_value() && "Engine::Saves: valid from just before OnStart to just after OnShutdown");
    return *SavedGameState;
}

const SavedGames& Engine::Saves() const
{
    assert(SavedGameState.has_value() && "Engine::Saves: valid from just before OnStart to just after OnShutdown");
    return *SavedGameState;
}

LevelChange& Engine::LevelChanges()
{
    assert(LevelChangeState.has_value()
           && "Engine::LevelChanges: valid from just before OnStart to just after OnShutdown");
    return *LevelChangeState;
}

const LevelChange& Engine::LevelChanges() const
{
    assert(LevelChangeState.has_value()
           && "Engine::LevelChanges: valid from just before OnStart to just after OnShutdown");
    return *LevelChangeState;
}

bool Engine::InstantiateShellBindings()
{
    if (!ContentState.has_value() || RuntimeWorldState == nullptr
        || VerbDispatcherState == nullptr)
    {
        return false;
    }

    Logger& log = LoggingState.GetLogger<Engine>();
    RuntimeAssets& assets = ContentState->Assets();
    const AssetLease lease = assets.Assets.LoadLease(kShellBindingsAsset, AssetType::Data);
    if (!lease.IsValid())
    {
        log.Warn("vocabulary: '{}' did not load, so the shell keeps its native handlers",
                 kShellBindingsAsset);
        return false;
    }

    ShellBindingLease = DataAssetCacheHandle(&assets.DataAssets,
                                             DataAssetHandle::FromToken(lease.OpaqueToken()));
    std::vector<std::string> errors;
    ShellBindingSet.InstantiateFrom(assets.DataAssets, ShellBindingLease.GetToken(),
                                    ShellBindingEnvironment(), errors);
    for (const std::string& error : errors)
        log.Error("vocabulary: {}", error);

    // Both, or neither: a half-bound stock menu is a menu with a row that
    // silently does nothing.
    return ShellBindingSet.Find(kShellResumeBinding) != nullptr
        && ShellBindingSet.Find(kShellQuitBinding) != nullptr;
}

void Engine::RegisterAuthoredEventCVars()
{
    ConsoleRegistry& registry = Console().Registry();
    // The console outlives the dispatcher, so it is looked up on each change.
    (void)registry.RegisterCVar({
        .Name = "authored.events.drain_budget",
        .Owner = "engine",
        .Type = CVarType::Int,
        .DefaultValue = static_cast<std::int64_t>(AuthoredEventDispatcher::kDefaultBudget),
        .CurrentValue = static_cast<std::int64_t>(EventDispatcherState->BudgetPerDrain()),
        .Flags = CVarFlags::None,
        .Help = "Subscriber calls one tick's event drain may make before it stops. A chain still "
                "running after authored.events.quarantine_after exhausted drains is quarantined.",
        .Source = { "engine" },
        .Min = 1.0,
        .Max = 1048576.0,
        .OnChange = [this](const CVarChangeContext& ctx) {
            if (EventDispatcherState != nullptr)
                EventDispatcherState->SetBudget(
                    static_cast<std::size_t>(std::get<std::int64_t>(ctx.NewValue)));
        },
    });
    (void)registry.RegisterCVar({
        .Name = "authored.events.queue_capacity",
        .Owner = "engine",
        .Type = CVarType::Int,
        .DefaultValue = static_cast<std::int64_t>(AuthoredEventDispatcher::kDefaultCapacity),
        .CurrentValue = static_cast<std::int64_t>(EventDispatcherState->Capacity()),
        .Flags = CVarFlags::None,
        .Help = "How many announced events may wait for the next drain. Overflow refuses the "
                "announcement rather than dropping one already queued.",
        .Source = { "engine" },
        .Min = 1.0,
        .Max = 1048576.0,
        .OnChange = [this](const CVarChangeContext& ctx) {
            if (EventDispatcherState != nullptr)
                EventDispatcherState->SetCapacity(
                    static_cast<std::size_t>(std::get<std::int64_t>(ctx.NewValue)));
        },
    });
    (void)registry.RegisterCVar({
        .Name = "authored.events.quarantine_after",
        .Owner = "engine",
        .Type = CVarType::Int,
        .DefaultValue = static_cast<std::int64_t>(EventDispatcherState->QuarantineAfterDrains()),
        .CurrentValue = static_cast<std::int64_t>(EventDispatcherState->QuarantineAfterDrains()),
        .Flags = CVarFlags::None,
        .Help = "How many consecutive drains a chain of events may exhaust the budget in before "
                "it is quarantined as runaway work. Sustained work, not a proven cycle: a finite "
                "chain longer than this many budgets is cut off too.",
        .Source = { "engine" },
        .Min = 1.0,
        .Max = 1024.0,
        .OnChange = [this](const CVarChangeContext& ctx) {
            if (EventDispatcherState != nullptr)
                EventDispatcherState->SetQuarantineAfter(
                    static_cast<std::size_t>(std::get<std::int64_t>(ctx.NewValue)));
        },
    });
#ifdef NDEBUG
    constexpr bool trapByDefault = false;
#else
    constexpr bool trapByDefault = true;
#endif
    EventDispatcherState->SetTrapOnQuarantine(trapByDefault);
    (void)registry.RegisterCVar({
        .Name = "authored.events.trap_on_quarantine",
        .Owner = "engine",
        .Type = CVarType::Bool,
        .DefaultValue = trapByDefault,
        .CurrentValue = trapByDefault,
        .Flags = CVarFlags::None,
        .Help = "Whether quarantining a runaway event chain also stops a debug build where it "
                "happens.",
        .Source = { "engine" },
        .OnChange = [this](const CVarChangeContext& ctx) {
            if (EventDispatcherState != nullptr)
                EventDispatcherState->SetTrapOnQuarantine(std::get<bool>(ctx.NewValue));
        },
    });
}

VerbBindingEnvironment Engine::ShellBindingEnvironment() const
{
    VerbBindingEnvironment environment;
    if (RuntimeWorldState != nullptr)
        environment = MakeVerbBindingEnvironment(RuntimeWorldState->Entities());
    if (ContentState.has_value())
    {
        const RuntimeAssets& assets = ContentState->Assets();
        environment.Assets = &assets.Registry;
        environment.DataAssets = &assets.DataAssets;
    }
    return environment;
}

void Engine::PublishSimulationAuthority()
{
    NetApplyConsoleAuthority(Console().Registry(), NetState.get());
    if (VerbDispatcherState != nullptr)
        VerbDispatcherState->SetCosmeticLog(
            NetState != nullptr && NetState->Role() == NetSessionRole::Host ? &CosmeticRelayState.Log() : nullptr);
    if (RuntimeWorldState == nullptr)
        return;
    ::World& entities = RuntimeWorldState->Entities();
    SimulationAuthority& fact = entities.EnsureResource<SimulationAuthority>();
    fact.Authoritative = NetState == nullptr || NetState->Role() != NetSessionRole::Client;
    fact.TickOffset = !fact.Authoritative && NetClockState.HasJoined() ? NetClockState.ArrivalOffset() : 0;

    // The pawn this client runs ahead is named on the timeline its commands are
    // stamped in, so what it does on a tick is what the authority does on that tick.
    PredictedSimulation predicted;
    if (!fact.Authoritative && NetClockState.HasJoined())
    {
        predicted.Entity = Prediction().Predicted();
        predicted.CommandTickOffset = NetClockState.CommandOffset();
    }
    entities.SetResource(predicted);
}

void Engine::RefreshShellBindings()
{
    if (!ContentState.has_value() || VerbDispatcherState == nullptr)
        return;
#ifdef SENCHA_ENABLE_UI
    // Whoever is playing at this machine is who a menu entry acts for.
    if (PauseMenuState != nullptr && RuntimeWorldState != nullptr)
        PauseMenuState->SetInstigator(LocalParticipantOf(RuntimeWorldState->Entities()));
#endif
    std::vector<std::string> errors;
    if (ShellBindingSet.Refresh(&ContentState->Assets().DataAssets, ShellBindingEnvironment(),
                                errors))
    {
        Logger& log = LoggingState.GetLogger<Engine>();
        for (const std::string& error : errors)
            log.Error("vocabulary: {}", error);
    }
}

void Engine::PublishWindowView()
{
#ifdef SENCHA_ENABLE_UI
    if (UiState == nullptr || PlatformState == nullptr)
        return;
    const SdlWindow* window = PlatformState->Windows.GetPrimaryWindow();
    if (window == nullptr)
        return;
    const WindowExtent extent = window->GetExtent();
    UiState->SetWindowView(0, UiWindowView{ RenderExtent{ extent.Width, extent.Height },
                                            window->GetDisplayScale() });
#endif
}

void Engine::RequestExit(ExitSource source)
{
    if (!Running)
        return;

    // Already asked and deferred. Coalesced rather than re-offered, because the
    // handler has a dialog up: holding Alt+F4, or a window manager repeating a
    // close, would otherwise stack one confirmation per event.
    if (ExitPending)
        return;

    static constexpr const char* kExitSourceNames[] = { "window close", "menu", "console", "game" };
    LoggingState.GetLogger<Engine>().Info("Exit requested by {}", kExitSourceNames[static_cast<std::size_t>(source)]);

    if (OnExitRequested && OnExitRequested(source) == ExitDecision::Defer)
    {
        ExitPending = true;
        return;
    }
    Running = false;
}

void Engine::ConfirmExit()
{
    if (!ExitPending)
        return;
    // Granted without consulting the handler again: it is the thing that asked.
    ExitPending = false;
    Running = false;
}

void Engine::CancelExit()
{
    ExitPending = false;
}

void Engine::StopImmediately()
{
    ExitPending = false;
    Running = false;
}

void Engine::SetPointerCaptured(bool captured)
{
    PointerCaptureRequested = captured;
    ApplyPointerCapture();
}

bool Engine::DebugOverlayTakesInput() const
{
#ifdef SENCHA_ENABLE_DEBUG_UI
    return DebugOverlayFeature != nullptr && TakesInput(DebugOverlayFeature->Input().Mode());
#else
    return false;
#endif
}

void Engine::ApplyPauseRequests()
{
    PauseStateInstance.Request(PauseSource::Diagnostics,
                               DebugOverlayPauseRequest(DebugOverlayTakesInput(), Configuration.Console));
    PauseStateInstance.SetSessionLive(NetState != nullptr && NetState->Role() != NetSessionRole::Standalone);
    PauseStateInstance.Apply(RuntimeLoop, RuntimeWorldState->Entities().TryGetResource<InputContextSet>());
}

void Engine::SetPrimaryWindowFocused(bool focused)
{
    PrimaryWindowFocused = focused;
    AudioState->SetWindowFocused(focused);
}

void Engine::ApplyPointerCapture()
{
    // The game's standing intent, and the two facts that can override it. The
    // request itself is never written here: a game that never asked for capture
    // must not acquire it when a menu closes, and one that did gets exactly
    // what it asked for back.
    const bool desired = PointerCaptureRequested && PrimaryWindowFocused && !DebugOverlayTakesInput()
                      && !PauseStateInstance.SuppressesPointerCapture();
    if (desired == PointerCaptureApplied)
        return;

    // No window to capture a pointer into on a headless host; the request is
    // still recorded so a query answers what the game asked for.
    if (PlatformState == nullptr)
        return;
    SdlWindow* window = PlatformState->Windows.GetPrimaryWindow();
    if (window == nullptr || window->GetHandle() == nullptr)
        return;
    SDL_SetWindowRelativeMouseMode(window->GetHandle(), desired);
    PointerCaptureApplied = desired;

    // Entering relative mode hides the cursor and takes it over; leaving puts it
    // back where the desktop kept it. Either way it has moved without the player
    // moving it, and the platform reports that the only way it reports movement
    // at all. Without this the first frame back from a menu turns the view by
    // however far the cursor had wandered across it -- which reads as the camera
    // snapping to the mouse, because that is exactly what it is doing.
    CaptureSettle.NotifyChanged();
}

#ifdef SENCHA_ENABLE_UI
UiService& Engine::Ui()
{
    assert(UiState != nullptr
           && "Engine::Ui: valid from just before OnStart to just after OnShutdown");
    return *UiState;
}

const UiService& Engine::Ui() const
{
    assert(UiState != nullptr
           && "Engine::Ui: valid from just before OnStart to just after OnShutdown");
    return *UiState;
}
#endif

RuntimeContent& Engine::Content()
{
    assert(ContentState.has_value()
           && "Engine::Content: valid from just before OnStart to just after OnShutdown");
    return *ContentState;
}

const RuntimeContent& Engine::Content() const
{
    assert(ContentState.has_value()
           && "Engine::Content: valid from just before OnStart to just after OnShutdown");
    return *ContentState;
}

PlatformServices& Engine::Platform()
{
    assert(PlatformState && "Engine::Platform: valid only when windowed, between Initialize and Shutdown");
    return *PlatformState;
}

const PlatformServices& Engine::Platform() const
{
    assert(PlatformState && "Engine::Platform: valid only when windowed, between Initialize and Shutdown");
    return *PlatformState;
}

PlatformServices* Engine::TryPlatform()
{
    return PlatformState.get();
}

const PlatformServices* Engine::TryPlatform() const
{
    return PlatformState.get();
}

GraphicsServices& Engine::Graphics()
{
    assert(GraphicsState && "Engine::Graphics: valid only when windowed, between Initialize and Shutdown");
    return *GraphicsState;
}

const GraphicsServices& Engine::Graphics() const
{
    assert(GraphicsState && "Engine::Graphics: valid only when windowed, between Initialize and Shutdown");
    return *GraphicsState;
}

GraphicsServices* Engine::TryGraphics()
{
    return GraphicsState.get();
}

const GraphicsServices* Engine::TryGraphics() const
{
    return GraphicsState.get();
}

JobSystem& Engine::Jobs()
{
    assert(FramePoolInstance && "Engine::Jobs: valid only between Initialize and Shutdown");
    return *FramePoolInstance;
}

const JobSystem& Engine::Jobs() const
{
    assert(FramePoolInstance && "Engine::Jobs: valid only between Initialize and Shutdown");
    return *FramePoolInstance;
}

AsyncTaskQueue& Engine::Tasks()
{
    assert(TaskQueueInstance && "Engine::Tasks: valid only between Initialize and Shutdown");
    return *TaskQueueInstance;
}

const AsyncTaskQueue& Engine::Tasks() const
{
    assert(TaskQueueInstance && "Engine::Tasks: valid only between Initialize and Shutdown");
    return *TaskQueueInstance;
}

SessionParticipantAdmission Engine::AdmitLocalParticipant()
{
    if (!Configuration.Runtime.HasLocalPlayer || RuntimeWorldState == nullptr)
        return {};

    // On a client the authority owns every participant, this machine's person
    // included, and it arrives replicated. Admitting one here as well is the
    // second provider that used to leave somebody driving a body the authority
    // knew nothing about while the one it did know about walked alongside.
    if (NetState != nullptr && NetState->Role() == NetSessionRole::Client)
        return {};

    return ParticipantProjection.AdmitLocal(RuntimeWorldState->Entities(),
                                            NetState != nullptr);
}

SessionParticipantAdmission Engine::AdmitSimulatedParticipant(
    InputActionSourceId source)
{
    if (RuntimeWorldState == nullptr)
        return {};
    return ParticipantProjection.AdmitSimulated(RuntimeWorldState->Entities(),
                                                source, NetState != nullptr);
}

ParticipantBodyChange Engine::RequestParticipantBody(EntityId participant)
{
    if (RuntimeWorldState == nullptr)
        return {};
    return ParticipantProjection.RequestBody(RuntimeWorldState->Entities(),
                                              participant, NetState != nullptr);
}

ParticipantBodyChange Engine::AssignParticipantBody(EntityId participant,
                                                    EntityId body)
{
    if (RuntimeWorldState == nullptr)
        return {};
    return ParticipantProjection.AssignBody(RuntimeWorldState->Entities(),
                                             participant, body, NetState != nullptr);
}

ParticipantControlChange Engine::SetParticipantControlSubject(
    EntityId participant, EntityId subject)
{
    if (RuntimeWorldState == nullptr)
        return {};
    return ParticipantProjection.SetControlSubject(
        RuntimeWorldState->Entities(), participant, subject);
}

ParticipantBodyRelease Engine::ReleaseParticipantBody(EntityId participant)
{
    if (RuntimeWorldState == nullptr)
        return {};
    return ParticipantProjection.ReleaseBody(RuntimeWorldState->Entities(), participant);
}

SessionParticipantRetirement Engine::RetireParticipant(EntityId participant)
{
    if (RuntimeWorldState == nullptr)
        return {};
    return ParticipantProjection.RetireParticipant(
        RuntimeWorldState->Entities(), participant);
}

void Engine::ProjectSessionStart()
{
    if (RuntimeWorldState == nullptr || NetState == nullptr)
        return;
    ParticipantProjection.ProjectSessionStart(RuntimeWorldState->Entities());
}

SessionParticipantRetirement Engine::RetireLocalParticipant()
{
    if (RuntimeWorldState == nullptr)
        return {};

    auto& entities = RuntimeWorldState->Entities();
    return ParticipantProjection.RetireParticipant(
        entities, LocalParticipantOf(entities));
}

void Engine::ResetNetSessionState()
{
    ReplicationState.Reset(RuntimeWorldState != nullptr ? &RuntimeWorldState->Entities() : nullptr);
    CVarPublisherState.Reset();
    CosmeticRelayState.Reset();
    ForgetToldContent(*this, LoggingState.GetLogger<Engine>());
    PeerCommandState.Reset();
    NetStatsState.Reset();
    NetClockState.Reset();
    PredictionState.Reset();
    InterpolationState.Reset();
}

NetSession* Engine::CreateNetSession(INetTransport& transport)
{
    if (NetState != nullptr)
        return nullptr;
    NetState = std::make_unique<NetSession>(transport);
    ResetNetSessionState();
    return NetState.get();
}

void Engine::DestroyNetSession()
{
    NetState.reset();
    ResetNetSessionState();
    PublishSimulationAuthority();
}

DefaultRenderPipeline* Engine::GetRenderPipeline()
{
    return EngineSystems.Get<DefaultRenderPipeline>();
}

const DefaultRenderPipeline* Engine::GetRenderPipeline() const
{
    return EngineSystems.Get<DefaultRenderPipeline>();
}

int Engine::Run(Game& game)
{
    if (!Initialize())
        return 1;

    game.AttachEngine(*this);

    // Storage, scene serializers, and the replicated table are three registries
    // filled in one pass from one set of declarations. They used to be filled
    // from three lists that nothing forced to agree, which is a way of saying
    // that a component could have storage and no serializer, or a place on the
    // wire and no column to land in. Now each component is named once and its
    // own schema decides which of the three it belongs in.
    //
    // The engine goes first so a game module adds to a known vocabulary rather
    // than being responsible for seeding it, and so game components take
    // runtime indices and wire keys after the engine's. Clear first: Run may be
    // called again in the same process.
    ComponentSerializerRegistry& serializers = SceneSerializerRegistry;
    serializers.Clear();
    PostEffectTypes = PostEffectCatalog{};
    RegisterEnginePostEffects(PostEffectTypes);
    MaterialShaderTypes = MaterialShaderCatalog{};
    RegisterEngineMaterialShaders(MaterialShaderTypes);
    RuntimeComponentSchemaState = WorldComponentSchema{};
    ReplicationLayoutState = ReplicationLayout{};

    ComponentRegistrar engineComponents(
        &RuntimeComponentSchemaState, &serializers, &ReplicationLayoutState);
    RegisterEngineComponents(engineComponents);

    ComponentRegistrar gameComponents(
        &RuntimeComponentSchemaState, &serializers, &ReplicationLayoutState);
    game.OnRegisterComponents(gameComponents);
    GameSerializers = { serializers, gameComponents.AddedSerializers() };

    std::string missingRuntimeComponent;
    if (!RuntimeComponentSchemaCoversSerializers(
            RuntimeComponentSchemaState,
            serializers,
            &missingRuntimeComponent))
    {
        LoggingState.GetLogger<Engine>().Error(
            "Runtime component schema is missing storage for serialized component '{}'.", missingRuntimeComponent);
        GameSerializers.TakeBack();
        RuntimeComponentSchemaState = WorldComponentSchema{};
        return 1;
    }

    // A replicated table that cannot be compiled is wrong for every session
    // this build would ever run, so it is reported here rather than discovered
    // later as a misread snapshot.
    if (ReplicationLayoutState.Error() != ReplicationLayoutError::None)
    {
        LoggingState.GetLogger<Engine>().Error(
            "Replicated component table is invalid ({}): {}.",
            ReplicationLayoutErrorToString(ReplicationLayoutState.Error()),
            ReplicationLayoutState.ErrorDetail());
        GameSerializers.TakeBack();
        RuntimeComponentSchemaState = WorldComponentSchema{};
        return 1;
    }

    std::string missingReplicatedComponent;
    if (!RuntimeComponentSchemaCoversReplication(
            RuntimeComponentSchemaState,
            ReplicationLayoutState,
            &missingReplicatedComponent))
    {
        LoggingState.GetLogger<Engine>().Error(
            "Runtime component schema is missing storage for replicated component '{}'.", missingReplicatedComponent);
        GameSerializers.TakeBack();
        RuntimeComponentSchemaState = WorldComponentSchema{};
        return 1;
    }

    RuntimeComponentSchemaState.Seal();
    ReplicationLayoutState.Seal();

    // What a client resumes simulating for itself, from the same table that
    // says what travels. Bound here rather than per session: the answer is a
    // fact of the build, and a session starting must not be the moment it is
    // first asked.
    PredictionState.Bind(ReplicationLayoutState);

    // Said once, at startup, because the alternative is finding out from a
    // value that will not stay where its owner put it. Which components are
    // declared predicted is a fact of the build, so this is decided before the
    // first frame rather than watched for.
    {
        std::vector<std::string_view> unresumed;
        CollectUnresumedPredictedComponents(ReplicationLayoutState, unresumed);
        Logger& log = LoggingState.GetLogger<Engine>();
        for (const std::string_view name : unresumed)
        {
            log.Warn("prediction: '{}' is declared Predicted, but re-running a "
                     "tick does not resume it. Its owner's copy will be put "
                     "back to the authority's last word at every snapshot and "
                     "not carried forward from there.",
                     name);
        }
    }

    assert(!RuntimeWorldState && "Engine::Run called with a live runtime world");
    RuntimeWorldState =
        std::make_unique<RuntimeWorld>(RuntimeComponentSchemaState);
    SpawnServiceState = std::make_unique<SceneSpawnService>(
        *RuntimeWorldState, RuntimeComponentSchemaState, SceneSerializerRegistry,
        Tasks(), LoggingState);
    NetPrefabState = std::make_unique<NetPrefabSpawner>(
        RuntimeComponentSchemaState, SceneSerializerRegistry, LoggingState);

    // The authored vocabulary, before anything can resolve a name against it.
    //
    // Declaring is not implementing. The catalog exists from here on, so
    // content mounted below and a game's own startup can name these operations
    // and be told when they do not exist; what each one does is bound further
    // down, once the owners -- the shell, the exit path, the game's own systems
    // -- are there to hold.
    {
        // Qualified: Engine::World() is the runtime world accessor, and names
        // the member before it names the type in here.
        ::World& entities = RuntimeWorldState->Entities();
        // The registries the hook declares into, before the hook: tags,
        // attributes, effects, abilities -- registries only, no queue, no
        // component, nothing that simulates. Every editor World installs these
        // too, so a name a module declares lands here exactly as it does there.
        // Movement is not among them: it is a feature a game opts into, and a
        // locomotion mode is declared once the game has, as the templates do.
        RegisterAbilityKit(entities);
        InstallAnimationVocabulary(entities);
        // The engine's character facts read movement's and the aim's components; a
        // game without them has no entity they answer for.
        (void)BindMovementAnimFacts(entities.GetResource<AnimFactProviders>());
        // The engine's defaults for what the zone layer asks; a game's own
        // rules are asked before them whenever it registers them.
        RegisterEngineZoneRules(entities);
        (void)BindLookAnimFacts(entities.GetResource<AnimFactProviders>());
        RegisterAnimationConsole(ConsoleState->Registry(), entities);
        InstallAuthoredVocabulary(entities);
        VerbRegistry& verbs = *FindVerbRegistry(entities);
        (void)InstallEngineVocabulary(entities);

        // Registration only: no entities, no engine state, nothing that starts
        // a service. The hook returns void, so what it got wrong is read off
        // the catalog afterwards rather than trusted to the module -- a process
        // whose content names a verb that was refused must not reach a frame.
        game.OnRegisterVocabulary(entities);
        game.OnRegisterPostEffects(PostEffectTypes);
        game.OnRegisterMaterialShaders(MaterialShaderTypes);
        // A refused shader leaves the game running without it, so it is a warning,
        // not a reason to stop.
        for (const std::span<const std::string> refusals : { PostEffectTypes.Refusals(), MaterialShaderTypes.Refusals() })
            for (const std::string& refusal : refusals)
                LoggingState.GetLogger<Engine>().Warn(refusal);

        if (const std::vector<std::string> errors = AuthoredInstallationErrors(entities);
            !errors.empty())
        {
            for (const std::string& error : errors)
                LoggingState.GetLogger<Engine>().Error("Vocabulary installation failed: {}", error);
            NetPrefabState.reset();
            SpawnServiceState.reset();
            RuntimeWorldState.reset();
            GameSerializers.TakeBack();
            RuntimeComponentSchemaState = WorldComponentSchema{};
            return 1;
        }

        // One dispatcher for this catalog, composed rather than discovered. A
        // game reaches it through Engine::TryVerbs to bind what it declared.
        VerbDispatcherState = std::make_unique<VerbDispatcher>(verbs);
        VerbDispatcherState->SetEntityIndex(entities.TryGetResource<PersistentEntityIndex>());
        VerbDispatcherState->SetWorld(&entities);
        VerbDispatcherState->SetLog(&LoggingState.GetLogger<VerbDispatcher>());
        QueryDispatcherState =
            std::make_unique<AuthoredQueryDispatcher>(*FindAuthoredQueryRegistry(entities));
        EventDispatcherState = std::make_unique<AuthoredEventDispatcher>(
            *FindAuthoredEventRegistry(entities), LoggingState.GetLogger<AuthoredEventDispatcher>());
        EventDispatcherState->SetWorld(&entities);
        GainedSpawnState = std::make_unique<GainedMemberSpawns>(*RuntimeWorldState, *SpawnServiceState, LoggingState,
                                                                EventDispatcherState.get());
        RegisterAuthoredEventCVars();
        // Authoritative until a session says otherwise, which is the answer
        // for every process a session never touches.
        entities.EnsureResource<SimulationAuthority>();
    }

    // The content stack, before the game exists as far as content is concerned:
    // OnStart sees a mounted, published stack rather than assembling one.
    ContentState.emplace(*this, LoggingState.GetLogger<Engine>());
    ContentState->Assets().Materials.UseShaders(MaterialShaderTypes);
    RegisterGameDataAssets(game, ContentState->Assets());
    ContentState->Mount();
    ContentState->Publish(RuntimeWorldState->Entities());
    VerbDispatcherState->SetDataAssets(&ContentState->Assets().DataAssets);
    LevelState.emplace(*this, *ContentState, LoggingState.GetLogger<Engine>());
    LevelChangeState.emplace(*this);
    SavedGameState.emplace(*this, Configuration.Runtime.SavesRoot.empty()
                                      ? std::filesystem::path()
                                      : std::filesystem::path(Configuration.Runtime.SavesRoot)
                                            / ApplicationFolderName(Configuration.App) / "saves");
    RegisterEngineSaveSections(*SavedGameState, *this);

    // The player's own settings, before the shell that offers them and before
    // the saved values are applied: the shell asks which of them this host
    // registered to decide what its options page has rows for, and a saved
    // setting whose cvar does not exist yet is queued rather than applied --
    // a volume arriving one run late is the kind of thing nobody reports.
    EngineConsoleBuiltins::RegisterPlayerSettingCVars(
        Console().Registry(),
        AudioState.get(),
        PlatformState != nullptr ? PlatformState->Windows.GetPrimaryWindow() : nullptr,
        RuntimeWorldState != nullptr ? &RuntimeWorldState->Entities() : nullptr);

#ifdef SENCHA_ENABLE_UI
    // After the content stack, because a screen leases out of it, and before
    // OnStart, so a game can open one from its startup hook.
    UiState = CreateUiServiceForPrimaryWindow(LoggingState, ContentState->Assets(), PlatformState.get());
    PublishWindowView();

    // Only where the host said it is an application. An editor or a tool has a window and a
    // ready UI layer, and neither declares that a player sits in front of it.
    if (Configuration.Runtime.ApplicationShell && UiState != nullptr && UiState->IsReady()
        && PlatformState != nullptr)
    {
        ComposeApplicationShell();
    }
#endif

    ConsoleService& console = Console();
    RegisterLevelCommands(console, *this);
    RegisterSavedGameCommands(console, *this);
    RegisterContentCommands(console, *this);
    RegisterDecalMarkCommands(console, *this);
    RegisterVocabularyCommands(console, *this);
    RegisterActorReadoutCommands(console, *this);
    RegisterLogicGraphCommands(console, *this);
    RegisterPlayRecordingCommands(console.Registry(), [this] { return EngineSystems.Get<PlayRecorder>(); });

    console.AdvancePhase(ConsolePhase::EngineReady);

    // Saved settings land here on purpose: after the engine's own cvars exist,
    // and before the startup script runs. That ordering is the precedence --
    // a +set on the command line is applied later and therefore wins over what
    // the player saved, which in turn wins over the defaults.
    //
    // A name no cvar claims yet is queued rather than dropped, so a setting for
    // a cvar the game module registers in OnStart is applied when it appears.
    //
    // No directory means no archive, so a default configuration cannot reach a
    // user's disk.
    if (!Configuration.Console.SettingsRoot.empty())
    {
        SettingsStore = std::make_unique<CVarArchive>(
            CVarArchive::FileFor(Configuration.Console.SettingsRoot, Configuration.App));
        SettingsStore->Load(console.Registry(), ConsolePhase::EngineReady);
        for (const std::string& diagnostic : SettingsStore->LoadDiagnostics())
            LoggingState.GetLogger<Engine>().Warn("{}", diagnostic);
    }

    // Running from the start of the lifecycle, not from the first frame, so
    // RequestExit means something during startup: a host that cannot load what
    // it was told to load has to be able to decline to run, and headless that
    // is the difference between exiting and spinning forever with no window to
    // close. The frame loop's exit predicate reads this before its first frame.
    Running = true;

    GameStartupContext startup{
        .Config = Configuration,
    };
    ConsoleBeforeGame = console.Registry().RegistrationMark();
    GameServicesState.emplace(RuntimeWorldState->Entities(), VerbDispatcherState.get(), QueryDispatcherState.get(),
                              LoggingState.GetLogger<GameServices>());
    game.OnStart(startup);
    console.AdvancePhase(ConsolePhase::GameLoaded);
    // Reported rather than discarded: these are the commands that decide what
    // this process is -- which map it loaded, which port it is hosting on, who
    // it is connecting to -- and a host with no overlay has no other way to
    // learn that one of them failed, or which port an ephemeral bind chose.
    LogConsoleExchange(LoggingState.GetLogger(kConsoleLogCategory), {},
                       console.ExecuteStartupScript(StartupScript));

    SystemRegisterContext registerSystems{
        .Config = Configuration,
        .Schedule = EngineSystems,
        .Presents = PresentsAWindow(Configuration),
    };
    // Input mapping is the engine's, not an opt-in a game assembles.
    //
    // It moved here when backing out of gameplay became an application
    // operation: the shell reads a mapped action, so the mapper has to exist in
    // a process whose game registered nothing at all. Registered before the
    // game's hook so the ordering edges a game declares against it already have
    // something to point at.
    RegisterInputSystems(EngineSystems, ContentState->Assets().DataAssets, LoggingState,
                         &RuntimeLoop.GetDiscontinuityBus());
    // Responses are the engine's too: a scene whose entities carry them runs them in a
    // process whose game registered nothing.
    (void)RegisterResponsesSystem(EngineSystems, RuntimeWorldState->Entities(),
                                  ResponsesSystem::Services{ .Clock = RuntimeLoop.GetSimulationClock(),
                                                             .Verbs = *VerbDispatcherState,
                                                             .Events = *EventDispatcherState,
                                                             .Queries = QueryDispatcherState.get(),
                                                             .Assets = &ContentState->Assets().Registry,
                                                             .DataAssets = &ContentState->Assets().DataAssets },
                                  console.Registry(), LoggingState);
    (void)RegisterLogicGraphSystem(EngineSystems, RuntimeWorldState->Entities(),
                                   LogicGraphSystem::Services{ .Clock = RuntimeLoop.GetSimulationClock(),
                                                               .Verbs = *VerbDispatcherState,
                                                               .Events = *EventDispatcherState,
                                                               .Queries = QueryDispatcherState.get(),
                                                               .Assets = &ContentState->Assets().Registry,
                                                               .DataAssets = &ContentState->Assets().DataAssets },
                                   console.Registry(), LoggingState);
    (void)RegisterSensorEventSystem(EngineSystems, RuntimeWorldState->Entities(), *EventDispatcherState, LoggingState);
    if (ReadsBackAction(Configuration))
    {
        EngineSystems.Register<PauseInputSystem>(PauseStateInstance, BackRouterInstance);
        EngineSystems.After<PauseInputSystem, InputActionResolveSystem>();
    }

    // Every host gets navigation: zones that cooked none cost it an empty
    // index, and a game reaches the queries through Schedule().Get<>().
    EngineSystems.Register<NavigationSystem>(*RuntimeWorldState, &Jobs(),
                                             &ConsoleState->Registry());

    // Every host resolves links: a world without one costs an empty query.
    // Before the game's hook, so a consumer orders itself after it.
    EngineSystems.Register<ResolvedLinksSystem>(*RuntimeWorldState, &ConsoleState->Registry(),
                                                &LoggingState.GetLogger<ResolvedLinksSystem>());
    EngineSystems.Register<AcousticLinkSystem>();
    EngineSystems.After<AcousticLinkSystem, ResolvedLinksSystem>();
    EngineSystems.Register<GravityFrameLinesSystem>(ConsoleState->Registry());

    if (PresentsAWindow(Configuration))
        EngineSystems.Register<PresentationSettingsSystem>(*LevelState, *RuntimeWorldState, ContentState->Assets(),
                                                           PostEffectTypes);

    // The engine domains' operations. Animation requests from authored content go
    // through the same door an ability's do.
    VocabularyBindings = std::make_unique<EngineVocabularyBindings>(
        RuntimeWorldState->Entities(), RuntimeLoop.GetSimulationClock(), *VerbDispatcherState);

    // Every host runs abilities: an actor granted one runs it in a process whose
    // game registered nothing for it. Before the game's hook, so movement and a
    // game's own systems order against these.
    RegisterAbilityKitSystems(EngineSystems,
                              AbilityHost{ .Verbs = VerbDispatcherState.get(),
                                           .Queries = QueryDispatcherState.get(),
                                           .Console = &console.Registry(),
                                           .Presents = PresentsAWindow(Configuration),
                                           .Logging = &LoggingState,
                                           .NameOnTheWire = [&replication = ReplicationState](EntityId entity) {
                                               return replication.NameOf(entity).Value;
                                           } });

    // Every host answers effects with reactions: an entity whose EffectReactions
    // name a profile is pushed and shaken in a process whose game registered
    // nothing for it. After every engine pass that applies effects.
    EngineSystems.Register<EffectReactionSystem>(
        EffectReactionSystem::Services{ .DataAssets = &ContentState->Assets().DataAssets,
                                        .Verbs = VerbDispatcherState.get(),
                                        .Log = &LoggingState.GetLogger<EffectReactionSystem>() });
    EngineSystems.After<EffectReactionSystem, EffectLifetimeSystem>();

    // Answered whether or not the game registers perception: a World nobody
    // scans has an empty frame, which answers Unavailable.
    VocabularyBindings->BindSavedGames(*SavedGameState, *VerbDispatcherState);
    HeldSceneSpawns& heldSpawns = EngineSystems.Register<HeldSceneSpawns>(*SpawnServiceState);
    VocabularyBindings->BindPerception(*QueryDispatcherState);
    VocabularyBindings->BindAttributes(*QueryDispatcherState);
    VocabularyBindings->BindAim(*QueryDispatcherState);
    VocabularyBindings->BindNavigation(*QueryDispatcherState);
    VocabularyBindings->BindGravity(*VerbDispatcherState, *QueryDispatcherState);
    VocabularyBindings->BindSplineFollowing(*VerbDispatcherState, *QueryDispatcherState);
    VocabularyBindings->BindCounters(*VerbDispatcherState, *QueryDispatcherState,
                                     LoggingState.GetLogger<CounterOperations>(), EventDispatcherState.get());

    // Only where a window presents: a server holds no attachments and no particles.
    if (PresentsAWindow(Configuration))
        InstallAttachments(RuntimeWorldState->Entities(), &LoggingState.GetLogger<Attachment>());

    // Every host animates: an entity that names a rig plays it, in a process whose
    // game registered nothing for it. Before the game's hook, so a game orders its
    // request producers against these.
    RegisterAnimationSystems(EngineSystems, &LoggingState,
                             AnimationHost{
                                 .Verbs = VerbDispatcherState.get(),
                                 .Console = &console.Registry(),
                                 .MachineDraws = PresentsAWindow(Configuration),
                                 .Jobs = &Jobs(),
                             });

    game.OnRegisterSystems(registerSystems);
    const std::vector<std::string> kitErrors = KitInstallationErrors(RuntimeWorldState->Entities(), EngineSystems);
    for (const std::string& error : kitErrors)
        LoggingState.GetLogger<Engine>().Error("Kit installation failed: {}", error);
    if (EngineSystems.Has<EquipmentSystem>())
        VocabularyBindings->BindEquipment(*VerbDispatcherState, *QueryDispatcherState);
    // After the game's systems, which is where physics is registered if at all.
    {
        PhysicsStepSystem* physics = EngineSystems.Get<PhysicsStepSystem>();
        const LocalCollisionSets* sets = physics != nullptr ? physics->GetCharacterMovers().LocalCollision() : nullptr;
        if (EngineSystems.Has<InventorySystem>())
            VocabularyBindings->BindInventory(sets, *VerbDispatcherState, *QueryDispatcherState);
        VocabularyBindings->BindSceneSpawns(*RuntimeWorldState, *SpawnServiceState, heldSpawns, sets,
                                            *VerbDispatcherState);
        PhysicsWorld* simulation = physics != nullptr ? &physics->GetSimulation() : nullptr;
        RegisterPoseGoals(EngineSystems, physics, Jobs(), console.Registry(),
                          LoggingState.GetLogger<PoseGoalSystem>());
        if (physics != nullptr)
        {
            LevelState->ConnectCollision(physics->GetShapeCache());
            InstallPhysicsBackendRelocation(RuntimeWorldState->Entities(), physics->GetSimulation(),
                                            physics->GetCharacterMovers());
            VocabularyBindings->BindPhysics(physics->GetSimulation(), *QueryDispatcherState,
                                            physics->GetCharacterMovers().LocalCollision());
            EngineSystems.Register<PosedHitBodySystem>(
                RuntimeWorldState->Entities(),
                PosedHitBodySystem::Services{ .Physics = &physics->GetSimulation(),
                                              .Movers = &physics->GetCharacterMovers(),
                                              .Log = &LoggingState.GetLogger<PosedHitBodySystem>() });
            EngineSystems.Register<PhysicsBodyLinesSystem>(ConsoleState->Registry(), physics->GetSimulation(),
                                                           &LoggingState.GetLogger<PhysicsBodyLinesSystem>());
            LetAbilityCuesFindSurfaces(EngineSystems, physics->GetSimulation());
            LetAbilitiesHoldThroughOpenings(EngineSystems, physics->GetCharacterMovers().LocalCollision());
            VocabularyBindings->BindJoints(physics->GetJoints(), *VerbDispatcherState, *QueryDispatcherState);
            VocabularyBindings->BindVehicles(physics->GetVehicles(), physics->GetSimulation(), *VerbDispatcherState,
                                             *QueryDispatcherState);
            const BodyCarrySystem& carries = EngineSystems.Register<BodyCarrySystem>(
                BodyCarrySystem::Services{ .Physics = &physics->GetSimulation(),
                                           .Movers = &physics->GetCharacterMovers(),
                                           .Events = EventDispatcherState.get() });
            EngineSystems.After<PhysicsStepSystem, BodyCarrySystem>();
            VocabularyBindings->BindCarrying(physics->GetSimulation(), carries, *VerbDispatcherState,
                                             *QueryDispatcherState);
            VocabularyBindings->BindSeats(physics->GetCharacterMovers(), *VerbDispatcherState, *QueryDispatcherState);
            RegisterSeatSystem(EngineSystems, *physics);
            VocabularyBindings->BindInteraction(physics->GetSimulation(), *EventDispatcherState, *VerbDispatcherState,
                                                physics->GetCharacterMovers().LocalCollision());
            EngineSystems.Register<JointBreakSystem>(physics->GetJoints(), *EventDispatcherState);
            EngineSystems.After<JointBreakSystem, PhysicsStepSystem>();
            // Projectiles fly through the physics the game registered, so a game
            // without physics launches none. After the ability pass, which is
            // where most launches come from, so a projectile flies on the tick it
            // is launched; before attributes resolve, so what it strikes that
            // tick is resolved that tick.
            ProjectileSystem& projectiles = RegisterProjectileSystem(
                EngineSystems, RuntimeWorldState->Entities(),
                ProjectileSystem::Services{ .Physics = &physics->GetSimulation(),
                                            .LocalCollision = physics->GetCharacterMovers().LocalCollision(),
                                            .Prefabs = NetPrefabState.get(),
                                            .Assets = &ContentState->Assets().Assets,
                                            .Events = EventDispatcherState.get(),
                                            .Clock = &NetClockState,
                                            .Interpolation = &InterpolationState,
                                            .Console = &console.Registry(),
                                            .Logging = &LoggingState,
                                            .Queries = QueryDispatcherState.get() });
            if (EngineSystems.Has<AbilitySystem>())
                EngineSystems.After<ProjectileSystem, AbilitySystem>();
            if (EngineSystems.Has<AttributeResolveSystem>())
                EngineSystems.After<AttributeResolveSystem, ProjectileSystem>();
            EngineSystems.After<EffectReactionSystem, ProjectileSystem>();
            VocabularyBindings->BindProjectiles(projectiles, *VerbDispatcherState);
            VocabularyBindings->BindStrikes(physics->GetSimulation(), physics->GetCharacterMovers().LocalCollision(),
                                            EventDispatcherState.get(), *QueryDispatcherState,
                                            *VerbDispatcherState);

            // After projectiles, whose stops it reads this tick; before attributes
            // resolve, so what it strikes is resolved this tick too.
            ContactLineSystem& lines = RegisterContactLineSystem(
                EngineSystems, RuntimeWorldState->Entities(),
                ContactLineSystem::Services{ .Physics = &physics->GetSimulation(),
                                             .Prefabs = NetPrefabState.get(),
                                             .Projectiles = &projectiles,
                                             .Events = EventDispatcherState.get(),
                                             .LocalCollision = physics->GetCharacterMovers().LocalCollision() });
            EngineSystems.After<ContactLineSystem, ProjectileSystem>();
            if (EngineSystems.Has<AttributeResolveSystem>())
                EngineSystems.After<AttributeResolveSystem, ContactLineSystem>();
            EngineSystems.After<EffectReactionSystem, ContactLineSystem>();
            VocabularyBindings->BindContactLines(lines, *VerbDispatcherState, *QueryDispatcherState);
            VocabularyBindings->BindFluidSolids(
                EngineSystems.Register<FluidSolidSystem>(
                    RuntimeWorldState->Entities(),
                    FluidSolidSystem::Services{ .Physics = &physics->GetSimulation(),
                                                .Prefabs = NetPrefabState.get(),
                                                .Assets = &ContentState->Assets().Assets,
                                                .Logging = &LoggingState }),
                *VerbDispatcherState);
            EngineSystems.Register<SoundBlockerSystem>(physics->GetSimulation());
        }
        EngineSystems.Register<AcousticVolumeSystem>();
        EngineSystems.Register<SplineFollowSystem>(EventDispatcherState.get());
        // Every host crosses links: with none resolved a tick costs a resource
        // lookup. After the bulk sweep it judges and before sensors observe it.
        LinkTraversalSystem::Services traversal = TraversalOfPhysics(physics, EngineSystems.Get<SeatSystem>(),
                                                                       EngineSystems.Get<BodyCarrySystem>());
        traversal.Events = EventDispatcherState.get();
        traversal.Streaming = [this] { return WorldStreaming(); };
        traversal.Console = &console.Registry();
        traversal.Log = &LoggingState.GetLogger<LinkTraversalSystem>();
        EngineSystems.Register<LinkTraversalSystem>(*RuntimeWorldState, std::move(traversal));
        EngineSystems.After<LinkTraversalSystem, ResolvedLinksSystem>();
        if (physics != nullptr)
        {
            EngineSystems.After<LinkTraversalSystem, PhysicsStepSystem>();
            EngineSystems.After<SeatSystem, LinkTraversalSystem>();
            EngineSystems.Register<GroundHistorySystem>(physics->GetSimulation());
        }
        if (EngineSystems.Has<CharacterControllerSystem>())
            EngineSystems.After<LinkTraversalSystem, CharacterControllerSystem>();
        if (EngineSystems.Has<SensorOverlapSystem>())
            EngineSystems.After<SensorOverlapSystem, LinkTraversalSystem>();
        // A vanished link's straddler is put in front of its plane before any character steps.
        if (EngineSystems.Has<DilatedCharacterStepSystem>())
            EngineSystems.After<DilatedCharacterStepSystem, LinkTraversalSystem>();
        CandidateEvaluatorState = std::make_unique<CandidateEvaluator>(
            *RuntimeWorldState, ContentState->Assets().CandidateOperations,
            simulation, QueryDispatcherState.get());
        // Here rather than beside the attachments, so particles collide with the
        // physics the game registered, if any.
        if (PresentsAWindow(Configuration))
        {
            if (simulation != nullptr)
            {
                EngineSystems.Register<FluidViewSystem>(*simulation, PostEffectTypes, console.Registry());
                EngineSystems.Register<FluidDisturbanceSystem>(*simulation, *VerbDispatcherState);
            }
            EngineSystems.Register<FluidSolidMeshSystem>(*ContentState->Assets().StaticMeshes);
            RegisterFootfallCues(EngineSystems, *VerbDispatcherState);
            DecalMarks& marks = RegisterDecalMarks(RuntimeWorldState->Entities(), console.Registry(),
                                                   Graphics().Frames.GetFramesInFlight());
            VocabularyBindings->BindDecalMarks(marks, ContentState->Assets().Materials,
                                               ContentState->Assets().DataAssets, *VerbDispatcherState);
            const PresentationSettingsSystem* presentation = EngineSystems.Get<PresentationSettingsSystem>();
            (void)RegisterParticleSystem(
                EngineSystems, RuntimeWorldState->Entities(), ContentState->Assets().DataAssets, console.Registry(),
                LoggingState,
                ParticleSources{ .Physics = simulation,
                                 .Presentation = presentation != nullptr ? &presentation->Current() : nullptr,
                                 .Jobs = &Jobs(),
                                 .LocalCollision = sets,
                                 .Marks = &marks,
                                 .Materials = &ContentState->Assets().Materials });
        }
    }
    // Every place a game binds has run.
    for (const AuthoredQueryId query : QueryDispatcherState->Unanswered())
    {
        LoggingState.GetLogger<Engine>().Warn(
            "Authored query '{}' is declared but nothing answers it",
            QueryDispatcherState->Registry().Get(query)->Name);
    }
    // After the game's, so whatever ordering constraints it declared already
    // exist when these are added.
    ContentState->RegisterSystems(EngineSystems);
    if (PhysicsStepSystem* physics = EngineSystems.Get<PhysicsStepSystem>())
    {
        physics->SetLog(&LoggingState.GetLogger<PhysicsStepSystem>());
        physics->SetDataAssets(&ContentState->Assets().DataAssets);
    }
    LetAgentsSayTheyArrived(EngineSystems, *EventDispatcherState);
    // Last, so that it closes before any system whose history it writes.
    EngineSystems.Register<PlayRecorder>(
        PlayRecorder::Services{ .Entities = RuntimeWorldState->Entities(),
                                .Clock = RuntimeLoop.GetSimulationClock(),
                                .Files = FilesOfApplication(Configuration, "recordings") },
        LoggingState.GetLogger<PlayRecorder>())
        .RegisterLimit(console.Registry());
    EngineSystems.Init();
    // What the startup script asked of systems that were not there yet, reported as the rest of it was.
    LogConsoleExchange(LoggingState.GetLogger(kConsoleLogCategory), {},
                       console.AdvancePhase(ConsolePhase::SystemsRegistered));

#ifdef SENCHA_ENABLE_UI
    // Over the scene, under the debug overlay, and after whatever the game added
    // to ApplicationUi in OnStart, so authored surfaces draw over a host's own UI;
    // its id lets a later feature order against it.
    UiRenderFeature* uiFeature = nullptr;
    UiTextureRenderFeature* uiTextureFeature = nullptr;
    if (UiState != nullptr && UiState->IsReady() && GraphicsState != nullptr)
    {
        RuntimeAssets& assets = ContentState->Assets();
        Renderer& renderer = GraphicsState->MainRenderer;
        uiFeature = renderer.AddFeature(
            std::make_unique<UiRenderFeature>(*UiState, assets.Textures.get()),
            FeatureRegistration{ .Id = kUiRenderFeatureId });
        if (uiFeature == nullptr)
            LoggingState.GetLogger<Engine>().Error("the authored UI render feature did not register");
        // Surfaces drawn into target textures, which materials sample: in the
        // Offscreen phase, so every pass that draws the world reads them.
        uiTextureFeature = renderer.AddFeature(
            std::make_unique<UiTextureRenderFeature>(*UiState, assets.Textures.get(),
                                                     assets.Materials.TargetTextures()),
            FeatureRegistration{ .Id = kUiTextureRenderFeatureId });
        if (uiTextureFeature == nullptr)
            LoggingState.GetLogger<Engine>().Error("the UI target texture render feature did not register");
    }
#endif

    CreateDebugOverlay();

    if (FrameDriverInstance != nullptr && kitErrors.empty())
    {
        RegisterFramePhases(game);
        if (!FrameTraceOutputPath.empty())
        {
            FrameTraceStore = std::make_unique<ChromeJsonFrameTrace>();
            FrameDriverInstance->SetTrace(FrameTraceStore.get());
        }
#ifdef SENCHA_ENABLE_RENDER_PROFILING
        // Arm the render capture for the whole run, every frame of a bounded one;
        // records only append once the mode latch makes Capture active
        // (render.profile.mode capture), so this is inert unless both are set.
        if (!ProfilingStores->CaptureOutputPath.empty())
            ProfilingStores->Capture.Start(ExitAfterFrames);
#endif
        FrameDriverInstance->Run();
        if (FrameTraceStore != nullptr
            && !FrameTraceStore->WriteTo(FrameTraceOutputPath))
        {
            LoggingState.GetLogger<Engine>().Error("Failed to write frame trace to '{}'.", FrameTraceOutputPath);
        }
#ifdef SENCHA_ENABLE_RENDER_PROFILING
        // Re-stamped here because the map is not known at graphics init.
        PublishCaptureEnvironment();
        if (!ProfilingStores->CaptureOutputPath.empty()
            && !EngineConsoleBuiltins::WriteRenderCapture(
                   ProfilingStores->Capture, Console().Registry(), ProfilingStores->CaptureOutputPath,
                   nullptr))
        {
            LoggingState.GetLogger<Engine>().Error("Failed to write render capture to '{}'.", ProfilingStores->CaptureOutputPath);
        }
#endif
    }

    // Admission closes before anything is torn down, the game's own hook
    // included: from here no producer can hand an operation a request it will
    // not live to run. The dispatcher itself stays until Engine::Shutdown has
    // shut the scheduled systems down, so an operation cancelling its queued
    // work there still has the dependency it reports through.
    if (VerbDispatcherState != nullptr)
        VerbDispatcherState->CloseAdmission();
    if (EventDispatcherState != nullptr)
        EventDispatcherState->CloseAdmission();

#ifdef SENCHA_ENABLE_UI
    // A page's Closed commit may read state the game frees in its hook, and the
    // options page saves settings itself, so pages close before both.
    if (PauseMenuState != nullptr && PauseMenuState->IsOpen())
        PauseMenuState->Close();
#endif
    // Before the game's hook, so a setting it changes during teardown is not
    // what decides whether the file is written. A run that changed nothing
    // writes nothing.
    if (SettingsStore != nullptr)
        (void)SettingsStore->Save(Console().Registry());
    SaveDebugWindows();
    SavedGameState->Finish();

    GameShutdownContext shutdown{
        .Config = Configuration,
    };
    game.OnShutdown(shutdown);
    // What a game asked of the engine and need not take back itself. The body
    // provider first, so nothing starts a spawn on a closed service.
    Participants().ProvideBody = {};
    SetPointerCaptured(false);
    // Systems first: they use the services.
    EngineSystems.Close();
    GameServicesState->Close();

    // The host's implementations, then the compiled bindings that named them.
    ResumeBinding.Reset();
    QuitBinding.Reset();
    VocabularyBindings.reset();
    ResumeOperation.reset();
    QuitOperation.reset();
#ifdef SENCHA_ENABLE_UI
    // Composed by this run, so dismantled by it, while the UI service its
    // screens live in is still up.
    PauseMenuState.reset();
    if (UiState != nullptr && ShellSurface.IsValid())
        UiState->DestroySurface(ShellSurface);
    ShellSurface = {};
#endif
    ShellBindingSet.Clear();
    // Before the content stack: these leases reference a cache inside it.
    ShellBindingLease.Reset();
#ifdef SENCHA_ENABLE_UI
    OptionsCatalogLease.Reset();
#endif
    VerbDispatcherState->SetDataAssets(nullptr);

#ifdef SENCHA_ENABLE_UI
    // The renderer outlives this run; the service and textures this feature
    // draws from do not.
    if (uiFeature != nullptr && !GraphicsState->MainRenderer.RemoveFeature(uiFeature))
    {
        LoggingState.GetLogger<Engine>().Critical("the authored UI render feature could not be removed; "
                                                 "a feature depending on it outlived the game's OnShutdown");
        std::abort();
    }
    // Its teardown withdraws what it published from the material cache's table,
    // which goes with the content stack below.
    if (uiTextureFeature != nullptr && !GraphicsState->MainRenderer.RemoveFeature(uiTextureFeature))
    {
        LoggingState.GetLogger<Engine>().Critical("the UI target texture render feature could not be removed; "
                                                 "a feature depending on it outlived the game's OnShutdown");
        std::abort();
    }
#endif
#ifdef SENCHA_ENABLE_UI
    // Before the content stack goes. A screen holds asset leases, and a lease
    // outliving the cache it references detaches from a destroyed owner.
    if (UiState != nullptr)
        UiState->Shutdown();
#endif

    // Task captures borrow loaders, caches, and serializers. Release unfinished
    // work while all of those owners (including the level loader) still exist.
    // Keep the stopped queue addressable for the level's cancellation path.
    Tasks().Stop();

    // Content teardown, in the one order that works: the game has just released
    // every lease it held, so the consumers of the stack are disconnected, then
    // the subtype registrations -- function pointers into the game module -- are
    // withdrawn while it is still mapped, and only then does the stack go.
    // The level goes before the content it loaded through, and its detaches
    // run while the game's zone-residency systems are still registered.
    SavedGameState.reset();
    LevelChangeState.reset();
    LevelState->Unload();
    LevelState.reset();
    ContentState->Disconnect(*RuntimeWorldState);
    (void)UnregisterGameDataAssets(ContentState->Assets(), LoggingState.GetLogger<Engine>());
    ContentState.reset();
#ifdef SENCHA_ENABLE_UI
    UiState.reset();
    // Saved above, before the game's shutdown hook. Dropped here so a second
    // Run starts from the file rather than from this run's synced revision.
    SettingsStore.reset();
    OptionsState = OptionsModel{};
#endif

    // Whatever the game and its systems put on the console can call into the module.
    Console().Registry().UnregisterSince(ConsoleBeforeGame);

    // Symmetric teardown of OnRegisterComponents above: retract the game's
    // serializers while the module is still mapped (the host unloads it after Run
    // returns). A module-owned serializer left in the registry would be freed at
    // exit, after dlclose, against unmapped code.
    GameSerializers.TakeBack();

    // Game component entries contain concrete registration function pointers
    // instantiated in the game module. Clear them before Engine::Run returns and
    // the host is allowed to unmap that module. RuntimeWorldState remains alive
    // until Engine::Shutdown, which also occurs inside Application::Run while the
    // module is mapped.
    RuntimeComponentSchemaState = WorldComponentSchema{};
    return kitErrors.empty() ? 0 : 1;
}

void Engine::ApplyPendingRenderProfileMode()
{
#ifdef SENCHA_ENABLE_RENDER_PROFILING
    ActiveProfileMode = PendingProfileMode;
    InstrumentationBundle = ResolveInstrumentationBundle(
        ActiveProfileMode, &FrameRenderStats, &RenderStatsRing, &FrameCpuScopes,
        ProfilingStores->GpuTimestamps.get(), &ProfilingStores->Capture);
    if (InstrumentationBundle.Stats != nullptr)
    {
        FrameRenderStats = RenderStats{};
        FrameRenderStats.FrameIndex = ++RenderStatsFrameIndex;
        FrameCpuScopes.ResetFrame();
    }
#endif
}

void Engine::PublishCaptureEnvironment()
{
#ifdef SENCHA_ENABLE_RENDER_PROFILING
    if (GraphicsState == nullptr)
        return;

    const VkPhysicalDeviceProperties& device =
        GraphicsState->PhysicalDevice.GetProperties();
    const auto version = [](std::uint32_t packed) {
        return std::to_string(VK_API_VERSION_MAJOR(packed)) + "."
             + std::to_string(VK_API_VERSION_MINOR(packed)) + "."
             + std::to_string(VK_API_VERSION_PATCH(packed));
    };

    const SdlWindow* window = PlatformState != nullptr ? PlatformState->Windows.GetPrimaryWindow() : nullptr;
    const float refreshHz = window != nullptr ? window->GetDisplayRefreshHz() : 0.0f;

    ProfilingStores->Capture.SetEnvironment({
        { "gpu_name", device.deviceName },
        { "gpu_vendor_id", std::to_string(device.vendorID) },
        { "gpu_device_id", std::to_string(device.deviceID) },
        { "gpu_device_type", std::to_string(static_cast<int>(device.deviceType)) },
        { "gpu_driver_version", std::to_string(device.driverVersion) },
        { "vulkan_api_version", version(device.apiVersion) },
        { "validation_enabled",
          Configuration.Graphics.EnableValidation ? "true" : "false" },
        { "frames_in_flight",
          std::to_string(Configuration.Graphics.FramesInFlight) },
        { "scratch_bytes_per_frame",
          std::to_string(Configuration.Graphics.FrameScratchBytesPerFrame) },
        { "build", Configuration.App.Build },
        { "engine_build", SENCHA_ENGINE_BUILD },
        { "build_type", SENCHA_BUILD_TYPE },
        { "map", LevelState.has_value() && LevelState->Loaded().has_value() ? LevelState->Loaded()->Name
                                                                             : std::string{} },
        { "present_wait", GraphicsState->Frames.IsPresentWaitEnabled() ? "true" : "false" },
        { "display_refresh_hz", std::to_string(refreshHz) },
    });
#endif
}

void Engine::PushRenderStatsFrame()
{
#ifdef SENCHA_ENABLE_RENDER_PROFILING
    if (InstrumentationBundle.Stats != nullptr
        && InstrumentationBundle.StatsHistory != nullptr)
    {
        InstrumentationBundle.StatsHistory->Push(FrameRenderStats);
    }
    if (InstrumentationBundle.Capture != nullptr
        && InstrumentationBundle.Capture->IsRecording())
    {
        // The timing sample for this frame was pushed just before this call.
        if (const TimingFrameSample* timing = TimingData.Latest())
            InstrumentationBundle.Capture->Append(*timing, FrameRenderStats);
    }
#endif
}

void Engine::CreateDebugOverlay()
{
#ifdef SENCHA_ENABLE_DEBUG_UI
    // Opt-out for hosts that own their own ImGui frontend (the editors); one
    // process can hold only one ImGui context over a window.
    if (!Configuration.Console.UiEnabled)
        return;
    if (GraphicsState == nullptr || PlatformState == nullptr)
        return;
    SdlWindow* window = PlatformState->Windows.GetPrimaryWindow();
    if (window == nullptr)
        return;

    const int uiScale =
        ChooseDebugUiScale(EngineConsoleBuiltins::ReadDebugUiScale(ConsoleState->Registry()), window->GetDisplayScale());
    auto overlay = std::make_unique<ImGuiDebugOverlay>(
        *DebugState, RuntimeLoop, *window, PlatformState->TextInput, GraphicsState->Instance,
        GraphicsState->Frames, uiScale, LoggingState.GetLogger<ImGuiDebugOverlay>());
    overlay->AddPanel<ConsolePanel>(DebugState->GetLogHistory(), *ConsoleState,
                                    LoggingState.GetLogger(kConsoleLogCategory));
    overlay->AddPanel<TimingPanel>(TimingData);
    // Registered once for the process; the session it reads comes and goes.
    overlay->AddPanel<NetStatsPanel>(NetState, NetStatsState, NetClockState,
                                     PredictionState, InterpolationState,
                                     ReplicationState, PeerCommandState,
                                     ConsoleState->Registry());
    if (const NavigationSystem* navigation = EngineSystems.Get<NavigationSystem>();
        navigation != nullptr && RuntimeWorldState != nullptr)
        overlay->AddPanel<NavigationPanel>(*RuntimeWorldState, *navigation);
    if (NavAgentSystem* agents = EngineSystems.Get<NavAgentSystem>();
        agents != nullptr && RuntimeWorldState != nullptr)
        overlay->AddPanel<NavAgentPanel>(RuntimeWorldState->Entities(), *agents);
    if (PerceptionSystem* perception = EngineSystems.Get<PerceptionSystem>();
        perception != nullptr && RuntimeWorldState != nullptr)
        overlay->AddPanel<PerceptionPanel>(RuntimeWorldState->Entities(), *perception);
#ifdef SENCHA_ENABLE_RENDER_PROFILING
    overlay->AddPanel<RenderStatsPanel>(
        ActiveProfileMode, RenderStatsRing, ConsoleState->Registry());
#endif
    for (auto& panel : PendingDebugPanels)
        overlay->AddPanel(std::move(panel));
    PendingDebugPanels.clear();
    DebugOverlayFeature = static_cast<ImGuiDebugOverlay*>(
        GraphicsState->MainRenderer.AddFeature(std::move(overlay)));
    // The renderer may have refused to set the overlay up.
    if (DebugOverlayFeature == nullptr)
        return;
    OfferBackToDebugOverlay();
    RestoreDebugWindows();
#endif
}

void Engine::SaveDebugWindows()
{
#ifdef SENCHA_ENABLE_DEBUG_UI
    if (SavedDebugWindows != nullptr)
        (void)SavedDebugWindows->Save(DebugOverlayFeature->Windows());
#endif
}

#ifdef SENCHA_ENABLE_DEBUG_UI
void Engine::OfferBackToDebugOverlay()
{
    DebugOverlayBack = BackRouterInstance.AddConsumer("debug_overlay", BackPriority::Diagnostics, [this] {
        return DebugOverlayFeature->Input().HandleBack(PrimaryWindowFocused);
    });
}

void Engine::RestoreDebugWindows()
{
    SavedDebugWindows = std::make_unique<DebugWindowFile>(Configuration.Console.SettingsRoot, Configuration.App,
                                                          LoggingState.GetLogger<DebugWindowFile>());
    SavedDebugWindows->Load(DebugOverlayFeature->Windows());
    DebugOverlayFeature->Input().SetOnClosed([this] { SaveDebugWindows(); });
}

void Engine::AddDebugPanel(std::unique_ptr<IDebugPanel> panel)
{
    if (panel == nullptr)
        return;
    if (DebugOverlayFeature != nullptr)
        DebugOverlayFeature->AddPanel(std::move(panel));
    else
        PendingDebugPanels.push_back(std::move(panel));
}
#endif

void Engine::RegisterEngineConsoleBuiltins(ConsoleService& console, DebugService& debug)
{
    ConsoleRegistry& registry = console.Registry();
    EngineConsoleBuiltins::RegisterLoggingCVars(registry, LoggingState);
    EngineConsoleBuiltins::RegisterConsoleCVars(registry, debug, Configuration.Console);
    EngineConsoleBuiltins::RegisterRuntimeCVars(registry, RuntimeLoop, Configuration.Runtime);
    EngineConsoleBuiltins::RegisterFramePacingCVars(
        registry, Configuration.Runtime, FrameDriverInstance);
    EngineConsoleBuiltins::RegisterRunControlCVars(
        registry, ExitAfterFrames, FrameTraceOutputPath, FrameDelayMs, FrameDelayPeriod);
#ifdef SENCHA_ENABLE_RENDER_PROFILING
    EngineConsoleBuiltins::RegisterProfilingCVars(registry, PendingProfileMode);
    EngineConsoleBuiltins::RegisterCaptureCommands(
        registry, ProfilingStores->Capture, PendingProfileMode, ProfilingStores->CaptureOutputPath);
#endif
    EngineConsoleBuiltins::RegisterHostCommands(
        console, [this] { RequestExit(ExitSource::Console); });
    registry.RegisterCommand({
        .Name = "participant_status",
        .Owner = "engine",
        .Usage = "participant_status",
        .Help = "Print participant, control, and session-projection state, then "
                "validate their invariants on demand.",
        .Callback = [this](ConsoleExecutionContext&,
                           std::span<const std::string>) {
            ConsoleResult result;
            result.Info(RuntimeWorldState == nullptr
                ? "no runtime world"
                : FormatSessionParticipantStatus(
                      RuntimeWorldState->Entities()));
            return result;
        },
    });
    EngineConsoleBuiltins::ApplyConfigAssignments(console, Configuration.Console);
}
