#pragma once

#include <app/BackRouter.h>
#include <app/DefaultRenderPipeline.h>
#include <render/MaterialShaderCatalog.h>
#include <render/post/PostEffectCatalog.h>
#include <app/OptionsModel.h>
#include <app/PauseState.h>
#include <input/PointerCaptureSettle.h>
#include <app/SessionParticipantProjection.h>
#include <net/NetMessageRouter.h>
#include <net/NetSession.h>
#include <app/EngineSchedule.h>
#include <app/GameServices.h>
#include <app/LevelChange.h>
#include <app/LoadedLevel.h>
#include <save/SavedGames.h>
#include <app/RuntimeContent.h>
#include <authored/AuthoredApi.h>
#include <authored/AuthoredEventDispatcher.h>
#include <authored/AuthoredQueryDispatcher.h>
#include <authored/VerbBindingSet.h>
#include <authored/VerbDispatcher.h>
#include <spatial/candidates/CandidateEvaluator.h>
#ifdef SENCHA_ENABLE_UI
#include <assets/data/DataAssetLease.h>
#include <ui/UiSurface.h>
#endif
#include <core/console/ConsoleLineFeed.h>
#include <core/console/ConsoleStartupScript.h>
#include <core/config/EngineConfig.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/WorldComponentSchema.h>
#include <input/PlatformEventRouter.h>
#include <net/ReplicationLayout.h>
#include <net/NetCosmeticRelay.h>
#include <net/NetHeldVerbs.h>
#include <net/NetCVarSync.h>
#include <net/NetSpawnPrefab.h>
#include <net/ClientPrediction.h>
#include <net/ReplicationInterpolation.h>
#include <net/NetStats.h>
#include <net/NetZoneStreaming.h>
#include <net/NetTickEstimator.h>
#include <net/PeerCommandRuntime.h>
#include <net/ReplicationRuntime.h>
#include <profiling/CpuScopeTimings.h>
#include <profiling/RenderInstrumentation.h>
#include <profiling/RenderStats.h>
#include <runtime/FrameTrace.h>
#include <runtime/RuntimeFrameLoop.h>
#include <time/TimingHistory.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#ifdef SENCHA_ENABLE_RENDER_PROFILING
#include <profiling/RenderCapture.h>
#endif

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class AsyncTaskQueue;
class AudioService;
class CaptionRuntime;
class ConsoleService;
class DebugService;
class DebugWindowFile;
class FrameDriver;
class Game;
class GpuTimestampPool;
struct GraphicsServices;
class CVarArchive;
class PauseMenu;
class UiService;
class IDebugPanel;
class ImGuiDebugOverlay;
class SdlGamepadCapture;
class JobSystem;
struct PlatformServices;
class RuntimeWorld;
class NetPrefabSpawner;
class SceneSpawnService;
class GainedMemberSpawns;
class EngineVocabularyBindings;
class RuntimeResumeOperation;
class ApplicationQuitOperation;

// Owns the runtime services, frame loop, unified entity world, schedule, and
// timing state. There is exactly one runtime entity universe per Engine run.
class Engine
{
public:
    explicit Engine(EngineConfig engineConfig);
    ~Engine();

    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;
    Engine(Engine&&) = delete;
    Engine& operator=(Engine&&) = delete;

    bool Initialize();
    void Shutdown();
    int Run(Game& game);

    // Where a graceful exit comes from. Told to the game's handler so it can
    // answer differently -- a confirmation for the menu's own Quit, none for a
    // console command an operator typed.
    enum class ExitSource : std::uint8_t
    {
        WindowClose,  // the window's close button, Alt+F4, the desktop asking
        Menu,         // the application shell's own exit entry
        Console,      // the `quit` command
        Game,         // the module's own call
    };

    enum class ExitDecision : std::uint8_t
    {
        Allow,
        // Withheld, and the game takes responsibility for calling ConfirmExit
        // or CancelExit later. Further requests coalesce into the pending one
        // rather than re-entering the handler.
        Defer,
    };

    // A game's chance to intervene before the loop stops: a save prompt, a
    // confirmation, a disconnect, a return to a front end.
    //
    // Installed in OnStart like every other policy. Every *graceful* source
    // reaches it -- the window button and Alt+F4 as much as the menu -- which
    // is what makes "a game can intercept application exit" true rather than
    // "a game can change what one button does". A renderer that failed and a
    // signal the process was sent do not: those are notifications that this is
    // ending, not requests, and a veto there would be a hang.
    std::function<ExitDecision(ExitSource)> OnExitRequested;

    void RequestExit(ExitSource source);
    // The module's own call, unchanged for callers that had no source to name.
    void RequestExit() { RequestExit(ExitSource::Game); }

    // Answering a deferred request. Both are no-ops when nothing is pending, so
    // a dialog that is dismissed twice cannot stop a later exit.
    void ConfirmExit();
    void CancelExit();
    [[nodiscard]] bool IsExitPending() const { return ExitPending; }

    // Ends the run without consulting anybody. For the endings that are not
    // requests: a device that failed, a process being told to stop.
    void StopImmediately();
    void SetStartupScript(ConsoleStartupScript script)
    {
        StartupScript = std::move(script);
    }
    [[nodiscard]] bool IsInitialized() const { return Initialized; }

    // The session, or null when this process is not hosting or joined. Null is
    // the normal case: a single-player game never constructs one, and every net
    // frame phase is a no-op without it. Callers check rather than assume, which
    // is why this is a Try and not a reference.
    [[nodiscard]] NetSession* TryNet() { return NetState.get(); }
    [[nodiscard]] const NetSession* TryNet() const { return NetState.get(); }
    // Constructs the session over `transport`, which the caller owns and must
    // outlive it. Returns null if one already exists.
    [[nodiscard]] NetSession* CreateNetSession(INetTransport& transport);
    void DestroyNetSession();
    void PublishSimulationAuthority();
    // Called once the session this process created is hosting. Every
    // participant admitted before it -- the person who played singleplayer and
    // then opened the game up -- gets the replication state a session-time
    // admission would have given it. Idempotent; a no-op without a session.
    void ProjectSessionStart();

    // Per-session replication state: the authority's identity mint and per-peer
    // baselines, or a client's map of what it has been told about. Reset with
    // the session, because all of it is session-transient.
    [[nodiscard]] ReplicationRuntime& Replication() { return ReplicationState; }
    // Which session-owned cvar values each peer has been told. Reset with the
    // session like everything else that is session-transient.
    [[nodiscard]] NetCVarPublisher& CVarPublisher() { return CVarPublisherState; }
    [[nodiscard]] NetCosmeticRelay& Cosmetics() { return CosmeticRelayState; }
    [[nodiscard]] NetLastingFactState& LastingFacts() { return LastingFactState; }
    // The input channel's per-peer arrival buffers, and the client half that
    // fills the wire. Session-transient for the same reason.
    [[nodiscard]] PeerCommandRuntime& PeerCommands() { return PeerCommandState; }
    [[nodiscard]] const PeerCommandRuntime& PeerCommands() const
    {
        return PeerCommandState;
    }
    // What the session is spending, as rates. Counting only: nothing reads it
    // to decide anything, so recording into it raises no ordering question.
    //-------------------------------------------------------------------------
    // World streaming
    //
    // A game that streams a world hands its partition runtime and loader over
    // once, and the engine drives both from then on: it updates streaming in
    // the zone-residency phase, keeps the world loaded around whoever this
    // machine drives, and -- in a session -- around every connected player as
    // well, offering each peer only its own neighbourhood.
    //
    // One call rather than four in a fixed order. Getting that order wrong was
    // silent, and a game had no way to know the order or reason to.
    //
    // Null on unload. The pointers are the game's to own; the engine only
    // borrows them, and holds nothing past a null.
    //-------------------------------------------------------------------------
    void SetWorldStreaming(WorldPartitionRuntime* partition,
                           AsyncZoneLoader* loader);
    [[nodiscard]] WorldPartitionRuntime* WorldStreaming() const
    {
        return StreamedWorld;
    }
    [[nodiscard]] AsyncZoneLoader* WorldStreamingLoader() const
    {
        return StreamedWorldLoader;
    }
    [[nodiscard]] NetZoneStreaming& ZoneStreaming() { return ZoneStreamingState; }

    [[nodiscard]] NetStats& NetTraffic() { return NetStatsState; }
    [[nodiscard]] const NetStats& NetTraffic() const { return NetStatsState; }
    // What the authority's clock is called, as seen from a client. Meaningless
    // on an authority, which is the machine defining it.
    [[nodiscard]] NetTickEstimator& NetClock() { return NetClockState; }
    [[nodiscard]] const NetTickEstimator& NetClock() const { return NetClockState; }
    // The one entity this machine simulates for itself rather than mirrors.
    // Inert until a client is given a pawn, which is every other configuration.
    [[nodiscard]] ClientPrediction& Prediction() { return PredictionState; }
    [[nodiscard]] const ClientPrediction& Prediction() const
    {
        return PredictionState;
    }
    // Everything else a client holds: mirrored along the authority's path at a
    // small delay rather than moved whenever a datagram lands. Inert on an
    // authority, which has nothing to mirror.
    [[nodiscard]] ReplicationInterpolation& Interpolation()
    {
        return InterpolationState;
    }
    [[nodiscard]] const ReplicationInterpolation& Interpolation() const
    {
        return InterpolationState;
    }

    // How a replicated entity that names a prefab is built on this machine.
    // Outlives any one session, because what it holds resident is content
    // rather than anything about a connection.
    [[nodiscard]] NetPrefabSpawner& NetPrefabs();

    // What a participant is made of, and where its body comes from. Registered
    // by the game, because it describes this game's idea of a player rather
    // than anything about a connection, so it outlives every session the
    // process runs.
    [[nodiscard]] ParticipantPolicies& Participants()
    {
        return ParticipantProjection.Policies();
    }
    [[nodiscard]] const ParticipantPolicies& Participants() const
    {
        return ParticipantProjection.Policies();
    }

    // Admits this process's own player through the same lifecycle a peer goes
    // through, and returns it. Idempotent: asking twice is the same person.
    //
    // Called by the game when its content is ready, because the engine cannot
    // observe a map load. Everything else about it is the engine's: a process
    // with no local player and a client both answer with nothing, the latter
    // because the authority owns every participant in a session and this
    // machine's arrives replicated like the rest.
    SessionParticipantAdmission AdmitLocalParticipant();

    // Adds a peerless simulated participant, such as a bot. Unlike the local
    // participant it does not take presentation control.
    SessionParticipantAdmission AdmitSimulatedParticipant(
        InputActionSourceId source);

    ParticipantBodyChange RequestParticipantBody(EntityId participant);
    // Never destroys `body`: a refused body stays the caller's to clean up.
    ParticipantBodyChange AssignParticipantBody(EntityId participant, EntityId body);
    ParticipantControlChange SetParticipantControlSubject(
        EntityId participant, EntityId subject);

    ParticipantBodyRelease ReleaseParticipantBody(EntityId participant);

    // Gives up this process's own player, if it has one. What it was driving is
    // let go of and its body reaped through the ordinary policy.
    //
    // Joining a session is the caller: a player provided locally before the
    // join is a second body standing where the authority's copy of this person
    // is about to appear.
    SessionParticipantRetirement RetireParticipant(EntityId participant);
    SessionParticipantRetirement RetireLocalParticipant();

    // Where a game's own payload kinds are answered. Registered by the game and
    // outlives any one session, because it describes what the game says rather
    // than who it is connected to -- the same lifetime as the spawn recipes.
    [[nodiscard]] NetMessageRouter& NetMessages() { return NetMessageState; }
    [[nodiscard]] const NetMessageRouter& NetMessages() const
    {
        return NetMessageState;
    }

    [[nodiscard]] EngineConfig& Config() { return Configuration; }
    [[nodiscard]] const EngineConfig& Config() const
    {
        return Configuration;
    }

    [[nodiscard]] LoggingProvider& Logging() { return LoggingState; }
    [[nodiscard]] const LoggingProvider& Logging() const
    {
        return LoggingState;
    }

    [[nodiscard]] DebugService& Debug();
    [[nodiscard]] const DebugService& Debug() const;
    [[nodiscard]] AudioService& Audio();
    [[nodiscard]] const AudioService& Audio() const;
    [[nodiscard]] CaptionRuntime& Captions();
    [[nodiscard]] const CaptionRuntime& Captions() const;
    [[nodiscard]] ConsoleService& Console();
    [[nodiscard]] const ConsoleService& Console() const;

    [[nodiscard]] PlatformServices& Platform();
    [[nodiscard]] const PlatformServices& Platform() const;
    [[nodiscard]] PlatformServices* TryPlatform();
    [[nodiscard]] const PlatformServices* TryPlatform() const;

    [[nodiscard]] GraphicsServices& Graphics();
    [[nodiscard]] const GraphicsServices& Graphics() const;
    [[nodiscard]] GraphicsServices* TryGraphics();
    [[nodiscard]] const GraphicsServices* TryGraphics() const;

    // What this game keeps for the run beside its systems. Valid from OnStart
    // onwards; the engine closes it after OnShutdown.
    [[nodiscard]] GameServices& Services();

    [[nodiscard]] EngineSchedule& Schedule() { return EngineSystems; }
    [[nodiscard]] const EngineSchedule& Schedule() const
    {
        return EngineSystems;
    }

    // Complete engine-plus-game runtime component vocabulary for this run.
    [[nodiscard]] WorldComponentSchema& RuntimeComponents()
    {
        return RuntimeComponentSchemaState;
    }
    [[nodiscard]] const WorldComponentSchema& RuntimeComponents() const
    {
        return RuntimeComponentSchemaState;
    }

    // Which components replicate and how their bytes are packed, compiled once
    // for this run. Sealed before OnStart, and read only by a session.
    [[nodiscard]] const ReplicationLayout& ReplicatedComponents() const
    {
        return ReplicationLayoutState;
    }

    // The sole runtime entity universe for this simulation. Persistent entities
    // live in partition zero and streamed zones occupy storage partitions inside
    // the same World.
    [[nodiscard]] RuntimeWorld& World();
    [[nodiscard]] const RuntimeWorld& World() const;

    // Runtime scene spawning: cooked scenes placed at play time, published in
    // request order at the async drain. Valid over the same span as World();
    // the engine connects it to the content stack before OnStart and
    // disconnects it after OnShutdown, so requests outside that span fail with
    // a status, not a crash.
    [[nodiscard]] SceneSpawnService& Spawns();

    // Whether the game wants the pointer captured: hidden and reporting
    // relative motion, the way a look control reads it. A request, not a
    // command: the platform owner applies it only while the window is focused
    // and no overlay is taking input, and re-applies it when those return, so
    // a game never has to know that the console opened on top of it. A
    // headless process records the request and does nothing.
    void SetPointerCaptured(bool captured);
    [[nodiscard]] bool IsPointerCaptureRequested() const { return PointerCaptureRequested; }

    // Whether the pointer has just been teleported by a capture change, and so
    // whether this frame's displacement is the player's. Driven by the frame
    // pump; public because the pump is what drives it.
    [[nodiscard]] PointerCaptureSettle& PointerCapture() { return CaptureSettle; }

    // This process's mounted content. Live from just before Game::OnStart until
    // just after Game::OnShutdown, which is the span a game may hold references
    // into it; every lease a game takes must be released by the end of
    // OnShutdown. Calling this outside Run is a programming error.
    [[nodiscard]] RuntimeContent& Content();
    [[nodiscard]] const RuntimeContent& Content() const;

    // What this process has loaded. Live over the same span as Content(), and
    // empty until something loads a scene or a world. Loading is all it does:
    // what a game makes of a loaded level -- a camera, a player, a focus -- the
    // game decides by watching the residency changes the load publishes.
    [[nodiscard]] LoadedLevel& Level();
    [[nodiscard]] const LoadedLevel& Level() const;

    // Replacing what is loaded, deferred to the zone-residency phase. Live over
    // the same span as Level().
    [[nodiscard]] LevelChange& LevelChanges();
    [[nodiscard]] const LevelChange& LevelChanges() const;

    // Writing and restoring saves. Live over the same span as Level().
    [[nodiscard]] SavedGames& Saves();
    [[nodiscard]] const SavedGames& Saves() const;

    [[nodiscard]] RuntimeFrameLoop& Runtime() { return RuntimeLoop; }
    [[nodiscard]] const RuntimeFrameLoop& Runtime() const
    {
        return RuntimeLoop;
    }

    [[nodiscard]] AsyncTaskQueue& Tasks();
    [[nodiscard]] const AsyncTaskQueue& Tasks() const;

    // The frame-lane fork/join pool. Its consumers are editor and asset-side —
    // source watching, project content mount, texture recook — and the runtime
    // frame deliberately has none: the zone-axis parallelism it was sized for was
    // measured not to pay at room scale and was retired with per-registry storage.
    // Disjoint storage partitions remain a valid axis if a workload ever clears the
    // dispatch floor. See docs/ecs/parallelization.md.
    [[nodiscard]] JobSystem& Jobs();
    [[nodiscard]] const JobSystem& Jobs() const;

    // Which components this host can serialize: the engine scene manifest plus
    // whatever the loaded game module registered through OnRegisterComponents.
    // Zone loading and any other scene read/write takes this explicitly.
    [[nodiscard]] const ComponentSerializerRegistry& SceneSerializers() const
    {
        return SceneSerializerRegistry;
    }

    // Every post effect type this process can run; a game adds to it from
    // Game::OnRegisterPostEffects.
    [[nodiscard]] PostEffectCatalog& PostEffects() { return PostEffectTypes; }
    [[nodiscard]] const PostEffectCatalog& PostEffects() const { return PostEffectTypes; }

    [[nodiscard]] MaterialShaderCatalog& MaterialShaders() { return MaterialShaderTypes; }

    [[nodiscard]] DefaultRenderPipeline* GetRenderPipeline();
    [[nodiscard]] const DefaultRenderPipeline* GetRenderPipeline() const;

    // Open gamepads, or null when the platform layer has not been brought up.
    // Present regardless of the debug UI: pads are ordinary input hardware.
    [[nodiscard]] SdlGamepadCapture* GetGamepadCapture() { return GamepadCaptureState.get(); }

    // Who is offered a platform event, in what order, and the guarantee that the
    // device snapshot is folded before any of them. A host adds a consumer once
    // at startup; the PumpPlatform phase drives it. See PlatformEventRouter.
    [[nodiscard]] PlatformEventRouter& PlatformEvents() { return PlatformEventRouterState; }

    // Where a game binds the implementations of the verbs it declared in
    // OnRegisterVocabulary, and where every authored producer in this process
    // sends its requests.
    //
    // Null outside the runtime World's lifetime, which is the same window as
    // Content() and Ui(). A game reaches it from OnStart or OnRegisterSystems,
    // once its own owners exist.
    [[nodiscard]] VerbDispatcher* TryVerbs() { return VerbDispatcherState.get(); }
    [[nodiscard]] const VerbDispatcher* TryVerbs() const { return VerbDispatcherState.get(); }

    // Same lifetime as TryVerbs.
    [[nodiscard]] AuthoredQueryDispatcher* TryAuthoredQueries() { return QueryDispatcherState.get(); }
    [[nodiscard]] const AuthoredQueryDispatcher* TryAuthoredQueries() const
    {
        return QueryDispatcherState.get();
    }

    // Candidate evaluation over the runtime World, with this host's physics
    // when the game registered it. Built after OnRegisterSystems, so a game
    // reaches it from OnStart or from a system's own phase method; null
    // before that and after shutdown.
    [[nodiscard]] CandidateEvaluator* TryCandidates() { return CandidateEvaluatorState.get(); }

    // Drained once per fixed tick, after fixed logic. Same lifetime as TryVerbs.
    [[nodiscard]] AuthoredEventDispatcher* TryAuthoredEvents() { return EventDispatcherState.get(); }
    [[nodiscard]] const AuthoredEventDispatcher* TryAuthoredEvents() const
    {
        return EventDispatcherState.get();
    }

    // The bindings the application shell's entries address, compiled against
    // the runtime catalog. The engine's own records are instantiated here at
    // startup; a game appends its own from OnStart and gives a menu entry one
    // of their keys, which is how an authored entry reaches a game verb
    // without the engine relating the two.
    [[nodiscard]] VerbBindingSet& ShellBindings() { return ShellBindingSet; }

    // The environment those bindings compile against: the runtime World's
    // catalog and vocabulary plus the content stack's asset metadata. What a
    // game passes when it appends its own asset to the set.
    [[nodiscard]] VerbBindingEnvironment ShellBindingEnvironment() const;

#ifdef SENCHA_ENABLE_UI
    // The authored UI layer: surfaces, screens, presentation models, semantic
    // actions. Valid from just before OnStart to just after OnShutdown -- it
    // holds asset leases, so it lives and dies inside the content stack's span.
    //
    // The engine drives it: Update after the game's frame-update systems, so an
    // action drained and acted on this frame is presented this frame; extraction
    // and the render feature follow from there.
    [[nodiscard]] UiService& Ui();
    [[nodiscard]] const UiService& Ui() const;

    // Null before OnStart, after OnShutdown, or when the document engine failed
    // to come up. A host that can carry on without menus checks this.
    [[nodiscard]] UiService* TryUi() { return UiState.get(); }

    // The application shell. Composed by the engine for any host that can
    // present one, so a game gets a working menu without assembling anything
    // -- and customises it by editing the model rather than by replacing the
    // machinery. Null in a process with no UI.
    [[nodiscard]] PauseMenu* TryPauseMenu() { return PauseMenuState.get(); }
    [[nodiscard]] const PauseMenu* TryPauseMenu() const { return PauseMenuState.get(); }

    void PublishWindowView();

    // The settings the shell's options page offers: those of kOptionsCatalogAsset, and rows a
    // game registers here.
    [[nodiscard]] OptionsModel& Options() { return OptionsState; }

    // Opens the options page over the pause menu, at a section when one is named. What a menu
    // entry for one section calls. Does nothing while the options page is open.
    void OpenOptions(std::string_view section = {});

    // This process's saved settings. Null before Run reaches its console phase.
    //
    // Public because saving is an explicit commit rather than something a frame
    // phase does: a settings screen calls Save when it closes, which is what
    // keeps a dragged slider from writing a file per frame. Shutdown saves too,
    // so a run that changed something from the console does not lose it.
    [[nodiscard]] CVarArchive* TrySettings() { return SettingsStore.get(); }
    [[nodiscard]] const CVarArchive* TrySettings() const { return SettingsStore.get(); }
#endif

    [[nodiscard]] PauseState& Pause() { return PauseStateInstance; }
    [[nodiscard]] const PauseState& Pause() const { return PauseStateInstance; }
    // Who gets Back, and in what order.
    [[nodiscard]] BackRouter& Back() { return BackRouterInstance; }

    // Whether the debug overlay is open and has the primary window's pointer and
    // keys. False in a process with no overlay.
    [[nodiscard]] bool DebugOverlayTakesInput() const;

#ifdef SENCHA_ENABLE_DEBUG_UI
    // The runtime debug overlay (console + timing panels, grave-key toggle).
    // Created by Run when windowed and Config().Console.UiEnabled. Null when
    // headless, opted out, or before Run.  Owned by the renderer as a render
    // feature.
    [[nodiscard]] ImGuiDebugOverlay* GetDebugOverlay() { return DebugOverlayFeature; }
    // Adds a game panel to the overlay. Valid any time after Initialize: the
    // overlay itself is created after the game's startup hooks (so it draws
    // over every scene feature), and panels added before then are queued and
    // attached at creation. Dropped when the overlay is opted out or absent.
    void AddDebugPanel(std::unique_ptr<IDebugPanel> panel);
#endif

private:
    PostEffectCatalog PostEffectTypes;
    MaterialShaderCatalog MaterialShaderTypes;
    // Frame-phase bodies and the state they sample. Registered once, from
    // EngineFramePhases.cpp; nothing outside the frame pipeline reads these.
    //
    // Split by what the bodies reach for, not by convenience: the simulation
    // half touches only the world, the schedule, and the clocks, so it runs
    // whether or not this process has a window. A headless host registers it
    // alone and steps the same frame the windowed host does, minus the phases
    // that would have had nothing to draw into.
    void RegisterFramePhases(Game& game);
    void SetPrimaryWindowFocused(bool focused);
    // Reconciles the capture request with focus and overlay state.
    void ApplyPointerCapture();
    // Tells PauseState about the overlay and the session, then applies it. Call
    // before the frame's ticks are budgeted and its actions resolved.
    void ApplyPauseRequests();
    void RegisterHostCommandPhase();
    void RegisterSimulationFramePhases();
    void RegisterNetFramePhases();
    void RegisterPresentationFramePhases(Game& game);
    [[nodiscard]] bool HasPresentation() const;
    [[nodiscard]] TimingHistory& Timing() { return TimingData; }
    // The renderer instrumentation bundle. Always present; its members are
    // non-null exactly while their render.profile.mode tier is active (all
    // null when profiling is compiled out).
    [[nodiscard]] const RenderInstrumentation& Instrumentation() const
    {
        return InstrumentationBundle;
    }
    // Applies the pending render.profile.mode once, at the top of the
    // extract phase, so one frame never sees two modes; resets the frame's
    // stats while counters are active.
    void ApplyPendingRenderProfileMode();
    // Pushes the finished frame's stats into the history ring; called after
    // the render phase so pass publishes are included. No-op below Counters.
    void PushRenderStatsFrame();
    // Stamps the capture envelope with the device, driver, and build a run
    // was recorded on. Called once graphics exist, before any frame runs.
    void PublishCaptureEnvironment();

#ifdef SENCHA_ENABLE_UI
    // The pause menu, its options page and what its entries do, on a surface of the window.
    void ComposeApplicationShell();
    void InstallStockEntryBehaviour();
    // Copies the catalog asset as it is now into OptionsState, so an edited one shows.
    void RefreshOptionsCatalog();
#endif

    void RegisterEngineConsoleBuiltins(ConsoleService& console, DebugService& debug);
    // Adds the default debug overlay to the main renderer. Called by Run after
    // the game's startup hooks so the overlay's MainColor draw follows every
    // scene feature the game registered.
    void CreateDebugOverlay();
#ifdef SENCHA_ENABLE_DEBUG_UI
    void OfferBackToDebugOverlay();
    // Opens the overlay's windows as the last run left them, and has them saved each
    // time the overlay closes.
    void RestoreDebugWindows();
#endif
    // Nothing in a process with no overlay.
    void SaveDebugWindows();

    // Removes the serializers the game module registered. Must run while the
    // module is still mapped: the serializer objects were constructed by it,
    // and freeing one afterwards runs a destructor that is no longer there.
    void RetractGameComponents();

    // The run scope: what Run releases itself, before it returns, rather than
    // leaving to Shutdown. See docs/architecture/engine-lifetime.md.
    [[nodiscard]] bool RunScopeReleased() const;

    // Everything session-transient, in one place, so creating and destroying a
    // session cannot reset two different lists of it.
    void ResetNetSessionState();

    EngineConfig Configuration;
    ComponentSerializerRegistry SceneSerializerRegistry;
    // Component identities the game module's registration added serializers
    // for, recorded so teardown does not need the game to list them again.
    std::vector<ComponentTypeId> GameSerializerTypes;
    LoggingProvider LoggingState;
    std::unique_ptr<DebugService> DebugState;
    std::unique_ptr<ConsoleService> ConsoleState;
    // Reads administration commands from the descriptor the process host named
    // (EngineConsoleConfig::CommandFd). Null unless it named one.
    std::unique_ptr<ConsoleLineFeed> CommandFeed;
    std::unique_ptr<AudioService> AudioState;
    std::unique_ptr<CaptionRuntime> CaptionState;
    std::unique_ptr<PlatformServices> PlatformState;
    // Owns the open gamepads. Stateful, unlike the keyboard and mouse adapter:
    // a pad has to be held open to report anything.
    std::unique_ptr<SdlGamepadCapture> GamepadCaptureState;
    PlatformEventRouter PlatformEventRouterState;
    PauseState PauseStateInstance;
    // Before its consumers, which hand their leases back to it as they go.
    BackRouter BackRouterInstance;
#ifdef SENCHA_ENABLE_UI
    std::unique_ptr<UiService> UiState;
    std::unique_ptr<CVarArchive> SettingsStore;
    std::unique_ptr<PauseMenu> PauseMenuState;
    OptionsModel OptionsState;
    DataAssetLease<OptionsCatalog> OptionsCatalogLease{ kOptionsCatalogAsset, kOptionsCatalogType };
    UiSurfaceId ShellSurface;
#endif
    std::unique_ptr<GraphicsServices> GraphicsState;
    // Destroyed after the systems, which hold references into it.
    std::optional<GameServices> GameServicesState;
    EngineSchedule EngineSystems;
    std::uint64_t ConsoleBeforeGame = 0;
    WorldComponentSchema RuntimeComponentSchemaState;
    ReplicationLayout ReplicationLayoutState;
    ReplicationRuntime ReplicationState;
    NetMessageRouter NetMessageState;
    NetCVarPublisher CVarPublisherState;
    NetCosmeticRelay CosmeticRelayState;
    NetLastingFactState LastingFactState;
    PeerCommandRuntime PeerCommandState;
    NetStats NetStatsState;
    NetZoneStreaming ZoneStreamingState;
    WorldPartitionRuntime* StreamedWorld = nullptr;
    AsyncZoneLoader* StreamedWorldLoader = nullptr;
    NetTickEstimator NetClockState;
    ClientPrediction PredictionState;
    ReplicationInterpolation InterpolationState;
    SessionParticipantProjection ParticipantProjection;
    std::unique_ptr<RuntimeWorld> RuntimeWorldState;
    // Constructed with the world; torn down before it (they borrow the world).
    std::unique_ptr<SceneSpawnService> SpawnServiceState;
    std::unique_ptr<GainedMemberSpawns> GainedSpawnState;
    std::unique_ptr<NetPrefabSpawner> NetPrefabState;
    // The authored half. The catalog is a resource of the world above; this is
    // the executable side of it, composed by the host and given back before the
    // owners its operations hold -- the shell and this engine -- go away. Run
    // states that order explicitly rather than relying on these declarations.
    // Loads the engine's shell binding asset and compiles it against the
    // runtime catalog. False when the asset is absent or the stock records did
    // not resolve, which is the same condition that leaves the shell without a
    // document to present.
    [[nodiscard]] bool InstantiateShellBindings();

    // Once per frame: rebuilds the shell's bindings when any asset they came
    // from has reloaded, so an edited record takes effect on the next click
    // and a removed one stops executing, and tells the shell's producers who
    // the local participant is now.
    void RefreshShellBindings();

    void RegisterAuthoredEventCVars();

    std::unique_ptr<VerbDispatcher> VerbDispatcherState;
    std::unique_ptr<AuthoredQueryDispatcher> QueryDispatcherState;
    std::unique_ptr<AuthoredEventDispatcher> EventDispatcherState;
    std::unique_ptr<CandidateEvaluator> CandidateEvaluatorState;
    // The stock shell's bindings, compiled against the runtime catalog. Derived
    // state: the authored records stay in the asset the lease holds.
    VerbBindingSet ShellBindingSet;
    DataAssetCacheHandle ShellBindingLease;
    std::unique_ptr<EngineVocabularyBindings> VocabularyBindings;
    std::unique_ptr<RuntimeResumeOperation> ResumeOperation;
    std::unique_ptr<ApplicationQuitOperation> QuitOperation;
    AuthoredApiBindings ResumeBinding;
    AuthoredApiBindings QuitBinding;
    // Declared after the services it connects and the world it publishes into,
    // so destruction alone would give them back in the right order. Run states
    // that order explicitly anyway: OnShutdown, Disconnect, then reset.
    std::optional<RuntimeContent> ContentState;
    bool PointerCaptureRequested = false;
    bool PointerCaptureApplied = false;
    // The pointer teleports when the mode changes; this is what stops that
    // being read as the player having moved it.
    PointerCaptureSettle CaptureSettle;
    bool PrimaryWindowFocused = true;
    // After the content it loads through, so it is destroyed before it.
    std::optional<LoadedLevel> LevelState;
    std::optional<LevelChange> LevelChangeState;
    std::optional<SavedGames> SavedGameState;
    RuntimeFrameLoop RuntimeLoop;
    ConsoleStartupScript StartupScript;
    std::unique_ptr<FrameDriver> FrameDriverInstance;
    std::unique_ptr<NetSession> NetState;
    TimingHistory TimingData;
    // Run-control state, written by app.exit_after_frames / frame.trace.output
    // / app.frame_delay_ms. Zero and empty leave each facility inert; the trace
    // store is allocated only for a run that armed an output path.
    std::uint64_t ExitAfterFrames = 0;
    double FrameDelayMs = 0.0;
    std::uint64_t FrameDelayPeriod = 1;
    std::string FrameTraceOutputPath;
    std::unique_ptr<ChromeJsonFrameTrace> FrameTraceStore;
    // Written by render.capture.output; the render capture is flushed here at
    // shutdown when profiling is compiled in and the run recorded in capture mode.
    std::string RenderCaptureOutputPath;
    // Instrumentation storage beside the timing history. The bundle's
    // pointers select into these per the active mode; the objects exist in
    // every build so consumers stay #ifdef-free at the publish points.
    RenderInstrumentation InstrumentationBundle;
    RenderStats FrameRenderStats;
    RenderStatsHistory RenderStatsRing;
    CpuScopeTimings FrameCpuScopes;
    RenderProfileMode ActiveProfileMode = RenderProfileMode::Off;
    // Written by the render.profile.mode cvar; consumed by the frame latch.
    RenderProfileMode PendingProfileMode = RenderProfileMode::Off;
    std::uint64_t RenderStatsFrameIndex = 0;
#ifdef SENCHA_ENABLE_RENDER_PROFILING
    RenderCapture RenderCaptureStore;
    // Behind a pointer so the module ABI surface stays free of Vulkan types.
    // Created with graphics; its query pools are created lazily on the first
    // Gpu-mode frame and destroyed in Shutdown while the device is alive.
    std::unique_ptr<GpuTimestampPool> GpuTimestampsPool;
#endif
#ifdef SENCHA_ENABLE_DEBUG_UI
    // Borrowed view of the renderer-owned overlay feature (event forwarding
    // and panel registration); cleared when graphics tear down.
    ImGuiDebugOverlay* DebugOverlayFeature = nullptr;
    // Null exactly when the overlay is.
    std::unique_ptr<DebugWindowFile> SavedDebugWindows;
    BackConsumerLease DebugOverlayBack;
    // Panels added before the overlay exists, attached at creation.
    std::vector<std::unique_ptr<IDebugPanel>> PendingDebugPanels;
#endif
    // Declared last: destroyed first, so task/worker threads are joined (and
    // pending commits dropped) before the worlds and services they reference.
    std::unique_ptr<AsyncTaskQueue> TaskQueueInstance;
    std::unique_ptr<JobSystem> FramePoolInstance;
    bool Initialized = false;
    bool Running = false;
    bool ExitPending = false;
    bool FramePhasesRegistered = false;
};
