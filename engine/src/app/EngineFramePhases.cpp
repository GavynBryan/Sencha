#ifdef SENCHA_ENABLE_UI
#include <profiling/CpuScopeTimings.h>
#include <app/PauseMenu.h>
#include <ui/UiService.h>
#endif
#include <abilities/AbilityPredictionJournal.h>
#include <anim/AnimRequestJournal.h>
#include <attach/AttachedLight.h>
#include <attach/Attachment.h>
#include <beam/Beams.h>
#include <camera/CameraRightingState.h>
#include <span/Span.h>
#include <logic/AttributeCrossed.h>
#include <app/Engine.h>
#include <app/Game.h>
#include <app/PresentationPhase.h>
#include <graphics/RenderExtent.h>
#include <input/InputActionState.h>
#include <input/SdlGamepadCapture.h>
#include <input/SdlInputCapture.h>
#include <jobs/AsyncTaskQueue.h>
#include <runtime/FrameDriver.h>
#include <runtime/spawn/NetPrefabSpawner.h>
#include <runtime/spawn/GainedMemberSpawns.h>
#include <runtime/spawn/SceneSpawnService.h>
#include <world/EntityDestruction.h>
#include <world/FocusPartitions.h>
#include <world/RuntimeWorld.h>
#include <time/TimingHistory.h>
#include <world/relocation/Relocation.h>
#include <zone/AsyncZoneLoader.h>
#include <zone/DisplacedEntities.h>
#include <zone/RecentLinkExits.h>
#include <zone/WorldPartitionRuntime.h>
#include <zone/ZoneHunting.h>
#include <zone/ZoneMembership.h>
#include <world/transform/PresentationLeans.h>
#include <world/transform/TransformHistory.h>
#include <core/console/ConsoleService.h>
#include <core/console/ConsoleTranscript.h>
#include <core/logging/RepeatedFailureLog.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <net/NetCVarSync.h>
#include <physics/CharacterMoverPool.h>
#include <physics/components/CharacterMoverLink.h>
#include <net/NetMessageRouter.h>
#include <net/NetOwnership.h>
#include <net/NetReplicationComponents.h>
#include <net/NetSession.h>
#include <net/ReplicationSnapshot.h>
#include <participant/LocalControl.h>
#include <physics/PhysicsStepSystem.h>
#include <prediction/PawnStateReplay.h>
#include <world/transform/TransformPropagation.h>

#ifdef SENCHA_ENABLE_DEBUG_UI
#include <debug/ImGuiDebugOverlay.h>
#endif

#include <SDL3/SDL.h>

#include <chrono>
#include <thread>

#include <graphics/vulkan/GraphicsServices.h>
#include <graphics/vulkan/Renderer.h>
#include <graphics/vulkan/TimingSampler.h>
#include <graphics/vulkan/VulkanFrameService.h>
#include <graphics/vulkan/VulkanSwapchainService.h>
#include <platform/PlatformServices.h>
#include <platform/SdlWindow.h>
#include <platform/SdlWindowService.h>

namespace
{
    [[nodiscard]] std::string LoadedLevelName(const Engine& engine)
    {
        const std::optional<LevelReference>& loaded = engine.Level().Loaded();
        return loaded.has_value() ? loaded->Name : std::string();
    }

#ifdef SENCHA_ENABLE_DEBUG_UI
    // An event with no window -- a key while nothing is focused, a device --
    // belongs to the primary as much as to anything.
    [[nodiscard]] bool IsPrimaryWindowEvent(const SDL_Event& event, std::uint32_t primaryWindow)
    {
        const std::uint32_t window = SdlEventWindowId(event);
        return window == 0 || window == primaryWindow;
    }

    // Asks the engine for the overlay at each event: the renderer owns it, and
    // may refuse to set it up.
    void RouteEventsToDebugOverlay(Engine& engine, std::uint32_t primaryWindow)
    {
        engine.PlatformEvents().AddConsumer(
            "debug_overlay",
            [&engine, primaryWindow](const SDL_Event& event) {
                ImGuiDebugOverlay* overlay = engine.GetDebugOverlay();
                return overlay != nullptr && IsPrimaryWindowEvent(event, primaryWindow)
                    && overlay->Input().HandleEvent(event);
            },
            [&engine](std::uint32_t) {
                if (ImGuiDebugOverlay* overlay = engine.GetDebugOverlay())
                    overlay->Input().EndPointerGesture();
            });
    }
#endif

    [[nodiscard, maybe_unused]] TimingWorldCounts WorldCountsOf(const World& world)
    {
        const FrameRelocations* relocations = world.TryGetResource<FrameRelocations>();
        if (relocations == nullptr)
            return {};
        return TimingWorldCounts{ .Relocations = static_cast<std::uint32_t>(relocations->All().size()),
                                  .RelocationsHighWater = static_cast<std::uint32_t>(relocations->HighWater()) };
    }
}

namespace
{
    void ReleaseAbandonedLeases(Engine& engine, const World& entities, std::uint64_t starting)
    {
        if (VerbDispatcher* verbs = engine.TryVerbs())
            verbs->ReleaseAbandoned(entities, starting);
    }

    void DrainAndSettle(Engine& engine, World& entities, const StoragePartitionSet& logic, std::uint64_t tick)
    {
        // Chains announced during fixed logic complete this tick.
        AuthoredEventDispatcher* events = engine.TryAuthoredEvents();
        if (events != nullptr)
            (void)events->Drain(tick);
        // Attributes are final for the tick from here; what they crossed is heard at the next drain.
        const std::span<const AttributeCrossing> crossings = SettleAttributes(entities, logic);
        if (events != nullptr)
            AnnounceAttributeCrossings(entities, crossings, *events);
    }

    // The poses of a zone that simulates no more are captured no more.
    void RestWhatStopped(World& world, std::span<const ZoneResidencyChange> changes)
    {
        StoragePartitionSet stopped;
        for (const ZoneResidencyChange& change : changes)
            if (change.Kind != ZoneResidencyChangeKind::Detaching && change.Previous.Simulated()
                && !change.Current.Simulated())
                stopped.Add(change.Partition);
        if (!stopped.Empty())
            SettleWorldTransformHistory(world, stopped);
    }

    // The shell's directions and Accept move through the open menu; then its
    // chosen entry is acted on.
    void UpdatePauseMenu(PauseMenu& menu, const World& world)
    {
        if (const InputActionState* actions = world.TryGetResource<InputActionState>())
            menu.Navigate(actions->Frame());
        menu.Update();
    }

    NetVerbNames VerbNamesOf(Engine& engine)
    {
        const ReplicationRuntime& replication = engine.Replication();
        const World& world = engine.World().Entities();
        return NetVerbNames{
            .Tags = world.TryGetResource<GameplayTagRegistry>(),
            .IdOf = [&replication](EntityId entity) { return replication.AuthorityEntities().TryFind(entity); },
            .WillBeNamed = [&world](EntityId entity) { return IsReplicated(world, entity); },
            .EntityOf = [&replication](NetEntityId id) { return replication.ClientEntities().TryResolve(id); },
        };
    }

    void PublishCosmetics(Engine& engine, NetSession& session, const FixedSimulationLoop& clock, Logger& log)
    {
        const VerbDispatcher* verbs = engine.TryVerbs();
        if (verbs == nullptr)
            return;
        const NetCosmeticRelay::PublishStats sent =
            engine.Cosmetics().Publish(session, verbs->Registry(), VerbNamesOf(engine),
                                       { .Index = clock.GetTickIndex(), .SecondsPerTick = clock.GetFixedDt() });
        if (sent.Messages > 0)
            engine.NetTraffic().RecordOut(NetTrafficKind::Cosmetic, sent.BytesQueued, sent.Messages);
        engine.Cosmetics().ReportLosses(log);
    }

    void ReceiveCosmetics(Engine& engine, std::span<const std::byte> payload, double tickSeconds, Logger& log)
    {
        VerbDispatcher* verbs = engine.TryVerbs();
        if (verbs != nullptr
            && !engine.Cosmetics().Receive(payload, *verbs, VerbNamesOf(engine),
                                           { .Index = engine.Replication().AppliedSnapshot(), .SecondsPerTick = tickSeconds }))
            log.Warn("net: the authority sent cosmetic verbs this build cannot read");
    }

    // A session-owned cvar arriving. Engine business rather than the game's, because the flag that says the
    // session owns it is the console's own.
    void ApplyCVar(ConsoleRegistry& console, std::span<const std::byte> payload, Logger& log)
    {
        NetCVarUpdate update;
        if (!NetDecodeCVarUpdate(payload, update) || !NetApplyCVarUpdate(console, update))
            log.Warn("net: refused a cvar update from the authority");
    }

    // False for every other kind, which the caller still has to answer.
    bool AppliedCVarOrCosmetics(Engine& engine, NetSessionRole role, std::span<const std::byte> payload,
                             double tickSeconds, Logger& log)
    {
        const auto kind = static_cast<NetPayloadKind>(payload[0]);
        if (kind == NetPayloadKind::CVar)
            ApplyCVar(engine.Console().Registry(), payload, log);
        else if (kind == NetPayloadKind::CosmeticVerb && role == NetSessionRole::Client)
            ReceiveCosmetics(engine, payload, tickSeconds, log);
        else
            return false;
        return true;
    }
}

// Defined here rather than in Engine.cpp so the phase bodies -- which reach
// deep into graphics, platform, and schedule state -- stay in one translation
bool Engine::HasPresentation() const
{
    return PlatformState != nullptr && GraphicsState != nullptr;
}

void Engine::SetWorldStreaming(WorldPartitionRuntime* partition,
                               AsyncZoneLoader* loader)
{
    StreamedWorld = partition;
    StreamedWorldLoader = loader;
}

void Engine::RegisterFramePhases(Game& game)
{
    if (FramePhasesRegistered || FrameDriverInstance == nullptr)
        return;

    // Presentation first, and not for cosmetic reasons: the driver runs a
    // phase's callbacks in registration order, and ResolveLifecycle is the one
    // phase both halves claim. The window observations have to land before the
    // transitions resolved from them.
    if (HasPresentation())
    {
        RegisterPresentationFramePhases(game);
    }
    else
    {
        (void)game;
        RegisterHostCommandPhase();
    }

    RegisterSimulationFramePhases();
    RegisterNetFramePhases();

    FrameDriverInstance->Register(FramePhase::Update, [this](PhaseContext& ctx) {
        if (FrameDelayMs > 0.0 && ctx.Runtime->GetCurrentFrame().WallTime.FrameIndex % FrameDelayPeriod == 0)
            std::this_thread::sleep_for(std::chrono::duration<double, std::milli>(FrameDelayMs));
    });

    FramePhasesRegistered = true;
}

// A headless host's terminal, pumped where every other input source is.
//
// PumpPlatform means "bring the outside world into this frame before anything
// reacts to it" -- that is what it does for a window's events, and a line
// someone typed at a server is the same kind of arrival. A process with no
// descriptor configured registers nothing, so the phase stays empty exactly as
// it was.
void Engine::RegisterHostCommandPhase()
{
    if (CommandFeed == nullptr)
        return;

    const Logger& log = Logging().GetLogger(kConsoleLogCategory);
    FrameDriverInstance->Register(FramePhase::PumpPlatform, [this, &log](PhaseContext&) {
        if (!CommandFeed->IsOpen())
            return;

        for (const std::string& line : CommandFeed->Poll())
        {
            if (line.empty())
                continue;

            const ConsoleResult result =
                Console().ExecuteLine(line, ConsoleValueSource{ "stdin" });
            LogConsoleExchange(log, line, result);
        }
    });
}

// The two net phases. Registered whether or not this process will ever host or
// join: without a session they are one null check each, and conditional
// registration would mean a session could not be created after the phases were
// wired -- which is exactly when `host` and `connect` run.
void Engine::RegisterNetFramePhases()
{
    Engine& engine = *this;
    FrameDriver& driver = *FrameDriverInstance;
    Logger& log = engine.Logging().GetLogger<Engine>();

    // The two flags track the client's outcome across frames so admission and
    // loss are logged once each, at the transition. The console cannot do it:
    // admission lands several round trips after `connect` returns, and a
    // headless client has no console view anyone watches.
    driver.Register(FramePhase::PumpNet,
                    [&engine, &log, wasClient = false, wasAdmitted = false, zoneDeferred = RepeatedFailureLog{}](
                        PhaseContext& ctx) mutable {
        NetSession* session = engine.TryNet();
        engine.PublishSimulationAuthority();
        if (session == nullptr)
        {
            // Destroyed via the console's own `disconnect`, which already
            // reported the outcome.
            wasClient = false;
            wasAdmitted = false;
            return;
        }

        // Unscaled wall time. Timeouts, resends, and clock sync are about how
        // long a peer has actually been silent; a paused or time-scaled
        // simulation must not stretch a peer's timeout along with it.
        const double now = ctx.Runtime->GetCurrentFrame().WallTime.UnscaledElapsed;

        // Published before the pump, so the keepalives and admissions that
        // leave inside it carry this frame's tick rather than the last one's.
        // An authority is the machine that defines the clock; a client sets it
        // too, harmlessly, so nothing has to branch on role to keep it fresh.
        const FixedSimulationLoop& simulation = ctx.Runtime->GetSimulationClock();
        session->SetLocalTick(simulation.GetTickIndex());

        // What this authority is serving, refreshed before the pump that hands
        // out admissions: a peer accepted during this Pump is told the map this
        // process has loaded as of now, rather than as of the last frame. The
        // loaded level owns which map was loaded; the session owns what it
        // announces; this is the only place the two meet.
        if (session->Role() == NetSessionRole::Host)
            session->SetAnnouncedMap(LoadedLevelName(engine));

        const std::vector<NetSession::Delivery> deliveries = session->Pump(now);
        engine.PublishSimulationAuthority();

        // Everything that arrived, counted before anything decides what to do
        // with it: traffic a build refuses is still traffic it paid for, and a
        // rate that only counted accepted messages would hide exactly the
        // pathologies worth seeing.
        NetStats& traffic = engine.NetTraffic();
        traffic.Sample(now);
        for (const NetSession::Delivery& delivery : deliveries)
        {
            traffic.RecordIn(delivery.Payload.empty()
                                 ? NetTrafficKind::Other
                                 : NetTrafficKindOf(static_cast<NetPayloadKind>(
                                       delivery.Payload[0])),
                             delivery.Payload.size());
        }

        // Logged rather than left to the console: a headless host has nobody
        // watching a console view, and who joined and who left is the first
        // thing anyone asks a server.
        for (const NetPeerEvent& event : session->PeerEvents())
        {
            if (event.Kind == NetPeerEventKind::Joined)
            {
                log.Info("net: peer {} joined from {}",
                         event.Peer.Value, NetAddressToString(event.Address));
                // Admission is what makes somebody a participant, and only the
                // authority performs it: a client receives players as
                // replicated state, so building one here as well would leave a
                // machine holding two representations of the same person.
                if (session->Role() == NetSessionRole::Host)
                {
                    (void)engine.ParticipantProjection.AdmitPeer(
                        engine.World().Entities(), event.Peer);
                }
            }
            else
            {
                log.Info("net: peer {} left ({})", event.Peer.Value, event.Reason);
                // Their baseline goes with them: it describes what a peer that
                // will never receive anything again was told, and their queued
                // input describes ticks nobody will simulate.
                engine.Replication().ForgetPeer(event.Peer);
                engine.PeerCommands().ForgetPeer(event.Peer);
                auto& entities = engine.World().Entities();
                // One owner releases the participant, driven subject, body,
                // ownership projection, and peer input source together.
                const SessionParticipantRetirement retired =
                    engine.ParticipantProjection.RetirePeer(entities, event.Peer);
                if (retired.Retirement.BodyReaped)
                {
                    log.Info("net: removed the pawn for peer {} that left",
                             event.Peer.Value);
                }
            }
        }

        const bool isClient = session->Role() == NetSessionRole::Client;
        const bool isAdmitted = isClient && session->IsConnected();

        if (isAdmitted)
        {
            // A player this process provided for itself before joining is now
            // somebody else's to simulate, and the authority's copy of this
            // person is on its way. Leaving it would leave a second body
            // standing where the player used to be.
            //
            // Cheap to ask every frame -- it walks the participants, of which
            // there is at most one marked local -- and it answers nothing at
            // all after the first time.
            (void)engine.RetireLocalParticipant();

            // Seeded from admission, then kept fresh by the snapshots below.
            // Only the seed comes from here: the keepalive's copy is refreshed
            // every few seconds, and feeding a stale number in every frame
            // would drag the estimate away from what snapshots just said.
            if (!engine.NetClock().HasEstimate())
            {
                engine.NetClock().Observe(session->AuthorityTick(),
                                          simulation.GetTickIndex(),
                                          session->RoundTripMicroseconds(),
                                          simulation.GetFixedDt());
            }

            // How much margin the authority wants on arriving input. It is the
            // machine doing the buffering, so it decides; the value reaches
            // here as a replicated cvar rather than as a second protocol field.
            if (const CVarMetadata* slack =
                    engine.Console().Registry().FindCVar("net.command_slack"))
            {
                if (const std::int64_t* ticks =
                        std::get_if<std::int64_t>(&slack->CurrentValue))
                {
                    engine.NetClock().SetSlackTicks(
                        static_cast<std::uint32_t>(std::max<std::int64_t>(0, *ticks)));
                }
            }

            // How often the authority speaks, for the same reason and by the
            // same route. Presenting a mirrored entity ahead of the newest
            // sample that can physically exist holds the last pose instead of
            // blending, so this term has to come from the machine that decides
            // it rather than be assumed to be every tick.
            if (const CVarMetadata* interval =
                    engine.Console().Registry().FindCVar("net.snapshot_interval"))
            {
                if (const std::int64_t* ticks =
                        std::get_if<std::int64_t>(&interval->CurrentValue))
                {
                    engine.Interpolation().SetSnapshotInterval(
                        static_cast<std::uint32_t>(std::max<std::int64_t>(1, *ticks)));
                }
            }
        }
        if (isAdmitted && !wasAdmitted)
        {
            log.Info("net: admitted as peer {} by {}",
                     session->LocalPeerId().Value,
                     NetAddressToString(session->Authority()));

            // A client that was never told what to load renders an empty world
            // and feels the authority's geometry through reconciliation, which
            // reads as rubber-banding rather than as the missing step it is.
            // Loaded through the console rather than by calling a game's map
            // handler directly, so the map a session brought in is recorded the
            // same way one typed at the console is.
            const std::string& announced = session->AnnouncedMap();
            const std::string loaded = LoadedLevelName(engine);
            if (announced.empty())
            {
                // An authority hosting before it loaded anything. It has nothing
                // to announce and does not say so later: a map loaded after this
                // point never reaches an already-admitted client.
            }
            else if (loaded.empty())
            {
                const ConsoleResult run = engine.Console().ExecuteTokens(
                    { "map", announced },
                    ConsoleValueSource{ "session admission" });
                if (run.Status != ConsoleStatus::Ok)
                {
                    log.Warn("net: could not load the announced map '{}'",
                             announced);
                }
            }
            else if (loaded != announced)
            {
                // Left as a report rather than a refusal. Whether a content
                // difference should end a session is the world-identity
                // question, and that is decided at the handshake or not at all.
                log.Error("net: the authority is serving '{}' but this process "
                          "loaded '{}'", announced, loaded);
            }
        }
        if (wasClient && !isClient)
        {
            // Refusal, timeout, or a kick; the reason names which.
            log.Info("net: session ended: {}",
                     session->JoinFailureReason().empty()
                         ? "disconnected"
                         : session->JoinFailureReason());
            // Whatever this machine was driving belonged to a session that no
            // longer exists. A timeout does not destroy the session, so without
            // this the client goes on predicting a pawn nothing will ever
            // correct, and holds the look control that stops it being given a
            // fresh one.
            (void)SetLocalControlSubject(engine.World().Entities(), EntityId{});
            engine.Prediction().SetPredicted(EntityId{});
        }
        wasClient = isClient;
        wasAdmitted = isAdmitted;

        // Snapshots are applied here, before the tick that will read them, and
        // outside any query -- applying one creates and destroys entities.
        // Deliveries must be drained whatever this process does with them, or
        // the transport's buffers and the peers' channel state never advance.
        // A host receives commands but never snapshots, so it must not stop
        // here; only a client that is not yet admitted has nothing to do.
        if (isClient && !isAdmitted)
            return;

        ::World& world = engine.World().Entities();
        for (const NetSession::Delivery& delivery : deliveries)
        {
            if (delivery.Payload.empty())
                continue;

            if (AppliedCVarOrCosmetics(engine, session->Role(), delivery.Payload,
                                    ctx.Runtime->GetSimulationClock().GetFixedDt(), log))
                continue;

            // The authority deciding which rooms this machine holds open. Only
            // recorded here; loading them is streaming's business and confirming
            // them waits until the world says they are attached.
            if (static_cast<NetPayloadKind>(delivery.Payload[0])
                == NetPayloadKind::ZoneScope)
            {
                NetZoneScopeUpdate update;
                if (NetDecodeZoneScopeUpdate(delivery.Payload, update))
                    engine.Replication().ApplyZoneScope(update, &engine.World(), &engine.NetPrefabs(),
                                                        &engine.Interpolation());
                else
                    log.Warn("net: refused a zone scope update from the authority");
                continue;
            }

            // A peer reporting a room loaded. What opens that zone for its
            // snapshots, so a peer naming one nobody granted it is trying to be
            // sent a part of the world the authority did not decide it should
            // see.
            if (static_cast<NetPayloadKind>(delivery.Payload[0])
                == NetPayloadKind::ZoneAck)
            {
                ZoneId zone;
                if (!NetDecodeZoneAck(delivery.Payload, zone)
                    || !engine.Replication().AcknowledgeZone(delivery.From, zone))
                {
                    log.Warn("net: refused a zone ack from peer {}",
                             delivery.From.Value);
                    session->StrikePeer(delivery.From, "unowed zone ack");
                }
                continue;
            }

            // What the authority believes this machine holds. Dev-only, and a
            // mismatch is logged rather than acted on: it exists to catch a
            // replication defect while somebody is looking for one.
            if (static_cast<NetPayloadKind>(delivery.Payload[0])
                == NetPayloadKind::DesyncHash)
            {
                std::uint64_t reportedTick = 0;
                const NetDesyncResult desync = engine.Replication().CheckDesync(
                    delivery.Payload, world, engine.ReplicatedComponents(),
                    &engine.Interpolation(), session->LocalPeerId(),
                    &reportedTick);
                if (desync.Diverged > 0)
                {
                    log.Warn("net: desync at tick {}: {} of {} entities differ; "
                             "first is net {} -- try net_entity {}",
                             reportedTick, desync.Diverged, desync.Compared,
                             desync.FirstDiverged.Value,
                             desync.FirstDiverged.Value);
                }
                continue;
            }

            // A player's request arriving. Buffered here and fed on the tick
            // clock, because a frame that runs several ticks owes a remote
            // player as many ticks of input as it gives the local one.
            if (static_cast<NetPayloadKind>(delivery.Payload[0])
                == NetPayloadKind::Command)
            {
                if (!engine.PeerCommands().Receive(delivery.From, delivery.Payload))
                {
                    log.Warn("net: refused a command from peer {}",
                             delivery.From.Value);
                    session->StrikePeer(delivery.From, "malformed command");
                }
                continue;
            }

            // A game's own message. Answered here, in the pump that answers
            // the engine's, rather than parked in a buffer for a system that
            // might read it -- which is what used to happen, to a buffer
            // nothing ever read.
            const std::uint8_t kind =
                static_cast<std::uint8_t>(delivery.Payload[0]);
            if (kind != static_cast<std::uint8_t>(NetPayloadKind::Snapshot))
            {
                const NetMessageContext message{
                    .From = delivery.From,
                    .Entities = world,
                    .Objects = &engine.Replication(),
                    .Body = std::span<const std::byte>(delivery.Payload)
                                .subspan(kNetPayloadKindBytes),
                };
                if (!engine.NetMessages().Route(session->Role(), kind, message))
                {
                    // A kind nothing answers and a kind whose handler said no
                    // are the same strike and entirely different problems: one
                    // sends somebody looking for a missing Bind, the other for
                    // why a request was rejected. Worth the extra lookup on a
                    // path that only runs when something already went wrong.
                    if (engine.NetMessages().IsBound(kind))
                    {
                        log.Warn("net: peer {} sent payload kind {} and it was "
                                 "refused", delivery.From.Value, kind);
                    }
                    else
                    {
                        log.Warn("net: nothing answered payload kind {} from "
                                 "peer {}", kind, delivery.From.Value);
                    }
                    session->StrikePeer(delivery.From, "unanswerable payload");
                }
                continue;
            }

            const SnapshotApplyResult applied =
                engine.Replication().Apply(delivery.Payload, world,
                                           engine.RuntimeComponents(),
                                           engine.ReplicatedComponents(),
                                           &engine.NetPrefabs(),
                                           &engine.Prediction(),
                                           &engine.Interpolation(),
                                           &engine.World());

            // Predicted animation requests the authority has decided are dropped;
            // the rest are reissued on top of the sets that just arrived. The
            // pawn's ability guesses go back on top of the records the same way.
            if (applied.Ok())
            {
                if (AnimRequestJournal* journal = world.TryGetResource<AnimRequestJournal>())
                    journal->Reconcile(world, applied.CommandAck);
                if (AbilityPredictionJournal* abilities = world.TryGetResource<AbilityPredictionJournal>())
                    abilities->Reconcile(world, applied.CommandAck, engine.TryVerbs());
            }

            // Start again from what the authority did, then re-run the ticks it
            // has not answered. Both halves are necessary: the state alone
            // rewinds the player by a round trip, and the input alone is what
            // this machine already guessed with.
            if (applied.ReconcilePredicted)
            {
                PawnReplayRequest replay;
                replay.Entities = &world;
                replay.Schema = &engine.RuntimeComponents();
                replay.Prediction = &engine.Prediction();
                if (PhysicsStepSystem* physics =
                        engine.Schedule().Get<PhysicsStepSystem>())
                {
                    // The snapshot may have changed what the replayed ticks collide with.
                    physics->SyncBodiesBetweenTicks(world);
                    replay.Movers = &physics->GetCharacterMovers();
                }
                replay.AckTick = applied.CommandAck;
                replay.FixedDeltaSeconds =
                    static_cast<float>(simulation.GetFixedDt());
                replay.Replay = engine.Prediction().IsEnabled();
                (void)ReplayPawnState(replay);
            }
            // Every snapshot is also a clock sample, and the freshest one
            // available: it leaves the authority stamped with the tick that
            // produced it, once a frame rather than once a keepalive.
            if (applied.Ok() && isAdmitted)
            {
                engine.NetClock().Observe(applied.Tick, simulation.GetTickIndex(),
                                          session->RoundTripMicroseconds(),
                                          simulation.GetFixedDt());
                // Before this frame's ticks, which read what the snapshot
                // just said against the authority's count.
                engine.PublishSimulationAuthority();
            }

            // An entity whose recipe this build does not have is alive, holds
            // the right state, and has nothing to draw it -- which reads as a
            // rendering bug from every direction except this one. Reported per
            // arrival rather than per frame: a recipe runs when an entity first
            // appears, so this is bounded by spawns and not by frame rate.
            // What the authority just said about ownership, turned into the one
            // fact this machine acts on. Here rather than in a system because
            // this is where the fact arrives and where structural work on
            // arriving state already happens: it settles before the frame's
            // first tick, so nothing has an ordering to declare against it, and
            // no tick runs having predicted a body this client no longer drives.
            if (isAdmitted)
            {
                engine.ParticipantProjection.ReconcileClientControl(
                    world, session->LocalPeerId(), engine.Prediction());
            }

            if (applied.PrefabsDeferred > 0)
            {
                log.Warn("net: {} spawn(s) named a prefab this machine could "
                         "not build; they were deferred rather than built bare "
                         "and the authority will describe them again",
                         applied.PrefabsDeferred);
            }

            // Only transient once ungated zones wait for this machine's word,
            // so one that lasts is worth a line at each end.
            if (applied.ZoneDeferred > 0 && zoneDeferred.Record())
            {
                log.Warn("net: snapshots name {} entit(ies) in zones not loaded here; "
                         "they are not acknowledged until those zones load",
                         applied.ZoneDeferred);
            }

            if (!applied.Ok())
            {
                // A snapshot that will not decode means the authority is
                // sending something this build cannot read. Logged rather than
                // fatal: the session's own strike machinery decides what to do
                // about a peer that keeps doing it.
                log.Warn("net: refused a snapshot ({})",
                         SnapshotApplyErrorToString(applied.Error));
            }
        }
        if (const auto ended = zoneDeferred.EndPeriod())
        {
            log.Info("net: snapshots are acknowledged again after naming unloaded zones "
                     "{} time(s) over {} frame(s)", ended->Failures, ended->Periods);
        }
    });

    // What zone accounts have left out is logged when it grows, which is once
    // per zone change that did not fit, not once a frame.
    driver.Register(FramePhase::FlushNet, [&engine, &log, accountsLogged = ReplicationRuntime::ZoneAccountTotals{}](
                                              PhaseContext& ctx) mutable {
        NetSession* session = engine.TryNet();
        if (session == nullptr)
            return;

        // Queued before the flush, so state produced by the simulation that
        // just ran leaves in the same frame that produced it rather than
        // waiting a full frame to go out.
        NetStats& traffic = engine.NetTraffic();
        if (session->Role() == NetSessionRole::Host)
        {
            ::World& world = engine.World().Entities();
            const ReplicationRuntime::ZoneScopeStats accounts =
                engine.Replication().PublishZoneAccounts(*session, engine.World());
            if (accounts.BytesQueued > 0)
                traffic.RecordOut(NetTrafficKind::Zone, accounts.BytesQueued);
            if (const ReplicationRuntime::ZoneAccountTotals& totals = engine.Replication().AccountTotals();
                totals.AbsentLeftOut != accountsLogged.AbsentLeftOut || totals.MovedRefused != accountsLogged.MovedRefused)
            {
                log.Warn(
                    "net: zone accounts have left out {} absent id(s) and refused {} member(s) a reliable message "
                    "cannot carry this session; those peers' imports disagree with the authority (net_zones)",
                    totals.AbsentLeftOut, totals.MovedRefused);
                accountsLogged = totals;
            }
            // Before the snapshot, which forgets the identities of what died since the last one.
            PublishCosmetics(engine, *session, ctx.Runtime->GetSimulationClock(), log);
            // Stamped with the simulation tick, not the frame counter: it is
            // the label a client compares its own prediction of that moment
            // against, and frames and ticks are not the same count.
            const ReplicationRuntime::PublishStats published =
                engine.Replication().Publish(
                    *session, world, engine.ReplicatedComponents(),
                    ctx.Runtime->GetSimulationClock().GetTickIndex(),
                    &engine.PeerCommands(), &engine.World());
            traffic.RecordOut(NetTrafficKind::Snapshot, published.BytesQueued,
                              published.SnapshotsSent);
            engine.Replication().ReportNotFinite(log, engine.ReplicatedComponents());

            // What the authority believes each peer holds, after the snapshot
            // that told them. Off unless net.desync_interval says otherwise.
            const ReplicationRuntime::DesyncStats probes =
                engine.Replication().PublishDesync(
                    *session, engine.ReplicatedComponents(),
                    ctx.Runtime->GetSimulationClock().GetTickIndex());
            if (probes.Reports > 0)
            {
                traffic.RecordOut(NetTrafficKind::Desync, probes.BytesQueued,
                                  probes.Reports);
            }

            // Cheap when nothing changed: it compares what each peer was last
            // told and sends only differences.
            const NetCVarPublisher::PublishStats cvars =
                engine.CVarPublisher().Publish(
                    *session, engine.Console().Registry());
            if (cvars.Updates > 0)
            {
                traffic.RecordOut(NetTrafficKind::CVar, cvars.BytesQueued,
                                  static_cast<std::uint32_t>(cvars.Updates));
            }
        }
        else if (session->Role() == NetSessionRole::Client)
        {
            // Queued after the ticks that resolved it, so the newest record a
            // command carries is this frame's rather than the previous one's.
            // Whatever the ring holds, exactly as it was captured. Nothing is
            // in it before the authority's clock has a name here, because a
            // record filed under a name the authority cannot place is one it
            // can never acknowledge.
            const std::size_t bytes = engine.PeerCommands().SendLocal(
                *session, engine.Prediction().Commands(),
                engine.Replication().AppliedAck());
            if (bytes > 0)
                traffic.RecordOut(NetTrafficKind::Command, bytes);

            // Rooms granted earlier that this machine has since finished
            // loading. Here rather than at the grant, because residency
            // processing runs between the pump that received it and this: a
            // zone that attached during this frame is confirmed in the same
            // frame it became real.
            const ReplicationRuntime::ZoneAckStats acked =
                engine.Replication().AcknowledgeResidentZones(*session,
                                                              engine.World());
            if (acked.Acks > 0)
                traffic.RecordOut(NetTrafficKind::Zone, acked.BytesQueued, acked.Acks);
        }

        session->Flush(ctx.Runtime->GetCurrentFrame().WallTime.UnscaledElapsed);
    });
}

// Everything a frame does that does not need a window: the async commit point,
// zone residency, the tick budget, the fixed ticks themselves, and the
// per-frame update. A headless host runs exactly this set.
void Engine::RegisterSimulationFramePhases()
{
    Engine& engine = *this;
    FrameDriver& driver = *FrameDriverInstance;
    auto& config = engine.Config();

    // The window half of this phase, when there is one, has already recorded
    // what it saw; this resolves the state machine from it. Headless there is
    // nothing to observe and the resolve is a no-op that keeps the frame state
    // reported correctly.
    driver.Register(FramePhase::ResolveLifecycle, [](PhaseContext& ctx) {
        ctx.Runtime->ResolveLifecycleTransitions();
    });

    driver.Register(FramePhase::DrainAsyncTasks, [&engine, &config](PhaseContext&) {
        AsyncDrainBudget budget;
        if (config.Runtime.AsyncCommitBudgetMs > 0.0)
        {
            budget.MaxTime = std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                std::chrono::duration<double, std::milli>(config.Runtime.AsyncCommitBudgetMs));
        }
        engine.Tasks().DrainCompletions(budget);
        // After completions so a spawn whose worker just finished can publish
        // this frame; the pump itself enforces request order.
        {
            const ScheduleFrameWorkScope timing(engine.Schedule(), "SpawnPump");
            engine.GainedSpawnState->Request();
            engine.Spawns().Pump();
            engine.GainedSpawnState->Settle();
        }
        engine.World().FlushLifecycleRequests();
    });

    driver.Register(FramePhase::ZoneResidency,
                    [&engine, &config, &travelLog = engine.Logging().GetLogger<ZoneHuntTravel>(),
                     &displacedLog = engine.Logging().GetLogger<DisplacedEntities>(),
                     &exitsLog = engine.Logging().GetLogger<RecentLinkExits>()](PhaseContext& ctx) {
        RuntimeWorld& runtimeWorld = engine.World();
        engine.Saves().Commit();
        engine.LevelChanges().Commit();
        engine.Saves().RestoreSections();

        // Streaming first, so a room a grant asked for this frame reaches
        // residency processing in this one rather than the next.
        if (WorldPartitionRuntime* partition = engine.WorldStreaming())
        {
            engine.ZoneStreaming().Update(
                runtimeWorld, engine.TryNet(),
                engine.Replication(), *partition, &engine.NetTraffic());
            if (AsyncZoneLoader* loader = engine.WorldStreamingLoader())
            {
                partition->Update(
                    ctx.Runtime->GetCurrentFrame().WallTime.UnscaledDt,
                    *loader, runtimeWorld);
            }
        }

        ZoneResidencyContext residency{
            .Config = config,
            .Entities = runtimeWorld.Entities(),
            .Changes = runtimeWorld.BeginResidencyProcessing(),
        };
        const WorldPartitionRuntime* hunted = engine.WorldStreaming();
        if (hunted != nullptr && !hunted->HasManifest())
            hunted = nullptr;
        if (hunted != nullptr)
            EnsureZoneHuntTravel(runtimeWorld.Entities())
                .Start(runtimeWorld, *hunted, residency.Changes, &travelLog);
        engine.Schedule().RunZoneResidency(residency);
        RestWhatStopped(runtimeWorld.Entities(), residency.Changes);
        runtimeWorld.FinalizeResidencyProcessing();
        auto& entities = runtimeWorld.Entities();
        if (DisplacedEntities* displaced = entities.TryGetResource<DisplacedEntities>())
            displaced->ReportRefusals(displacedLog);
        if (RecentLinkExits* exits = entities.TryGetResource<RecentLinkExits>())
            exits->ReportRefusals(exitsLog);
        FocusPartitions& focus = entities.HasResource<FocusPartitions>() ? entities.GetResource<FocusPartitions>()
                                                                          : entities.AddResource<FocusPartitions>();
        if (hunted != nullptr)
            hunted->FocusPartitions(runtimeWorld, focus.Partitions);
        else
            focus.Partitions.Clear();
        if (hunted != nullptr)
        {
            const FixedSimulationLoop& clock = ctx.Runtime->GetSimulationClock();
            EnsureZoneHuntTravel(runtimeWorld.Entities())
                .Advance(runtimeWorld, *hunted, clock.GetTickIndex(), clock.GetFixedDt(),
                         &travelLog);
        }
        engine.LevelChanges().Advance();
        engine.Saves().Advance();
        engine.Level().SettleMissingOccupants();
    });

    driver.Register(FramePhase::ScheduleTicks, [&engine, &config](PhaseContext& ctx) {
        const FrameZoneView& zones = engine.World().BuildFrameView();
        ctx.Zones = &zones;
        engine.ApplyPauseRequests();
        ctx.Runtime->ScheduleFixedTicks();

        // After the tick budget so the frame view is settled, and before the
        // ticks themselves consume what it produces.
        PreSimulateContext preSimulate{
            .Config = config,
            .Runtime = *ctx.Runtime,
            .Input = *ctx.Input,
            .Entities = *zones.Entities,
            .Partitions = zones.Logic,
        };
        engine.Schedule().RunPreSimulate(preSimulate);
    });

    driver.Register(FramePhase::Simulate,
                    [&engine, &config,
                     &traversalLog = engine.Logging().GetLogger<ZoneTraversalTable>()](PhaseContext& ctx) {
        const FrameZoneView& zones = *ctx.Zones;
        ::World& entities = *zones.Entities;

        // FixedTicks counts ticks already finished this frame, so the remainder
        // including this one is what a burst-splitting system needs.
        const RuntimeFrameSnapshot& frame = ctx.Runtime->GetCurrentFrame();
        const std::uint32_t ticksLeft =
            frame.Budget.TicksToRunThisFrame > frame.FixedTicks
                ? frame.Budget.TicksToRunThisFrame - frame.FixedTicks
                : 1u;

        FixedLogicContext logic{
            .Config = config,
            .Runtime = *ctx.Runtime,
            .Time = ctx.CurrentTick,
            .Entities = entities,
            .Partitions = zones.Logic,
            .TicksLeftInFrame = ticksLeft,
        };
        ReleaseAbandonedLeases(engine, entities, ctx.CurrentTick.TickIndex);
        engine.Schedule().RunFixedLogic(logic);

        DrainAndSettle(engine, entities, zones.Logic, ctx.CurrentTick.TickIndex);
        // What the pass and its chains asked to end, ends with them, before physics.
        DestroyRequestedEntities(entities);

        PhysicsContext physics{
            .Config = config,
            .Runtime = *ctx.Runtime,
            .Time = ctx.CurrentTick,
            .Entities = entities,
            .Partitions = zones.Physics,
            .Logic = &zones.Logic,
        };
        engine.Schedule().RunPhysics(physics);

        PropagateTransforms(
            entities,
            zones.Simulated,
            TransformPropagationDomain::Simulation,
            config.Runtime.TransformForceFullPropagation);

        PostFixedContext postFixed{
            .Config = config,
            .Runtime = *ctx.Runtime,
            .Time = ctx.CurrentTick,
            .Entities = entities,
            .Partitions = zones.Logic,
        };
        engine.Schedule().RunPostFixed(postFixed);

        // After every movement source of the tick, before its pose is captured.
        if (const WorldPartitionRuntime* partition = engine.WorldStreaming();
            partition != nullptr && partition->HasManifest())
        {
            EnsureZoneTraversalTable(entities).Advance(
                engine.World(), partition->Index(), zones,
                &traversalLog);
        }
        else if (ZoneTraversalTable* table = entities.TryGetResource<ZoneTraversalTable>())
        {
            table->Idle();
        }

        // Last thing in the tick, so the captured pose is the one this tick
        // finished with. A frame-wide discontinuity has no meaningful previous
        // pose to blend from, so it collapses every history instead.
        CaptureWorldTransformHistory(
            entities,
            zones.Simulated,
            HasRuntimeFrameEvent(ctx.Runtime->GetCurrentFrame().Events,
                                 RuntimeFrameEventFlags::TemporalDiscontinuity));
        SetFrameRelocationsTicksRun(entities, ctx.CurrentTick.TickIndex + 1);
    });

    driver.Register(FramePhase::Update, [&engine, &config, &leansLog = engine.Logging().GetLogger<PresentationLeans>(),
                                         &rightingLog = engine.Logging().GetLogger<CameraRightingState>()](
                                            PhaseContext& ctx) {
        const RuntimeFrameSnapshot& rf = ctx.Runtime->GetCurrentFrame();
        const FrameZoneView& zones = *ctx.Zones;
        ::World& entities = *zones.Entities;

        RenderExtent presentedExtent{};
        if (engine.HasPresentation())
        {
            const VkExtent2D swapchainExtent = engine.Graphics().Frames.PrimarySwapchain().GetExtent();
            presentedExtent = RenderExtent{ swapchainExtent.width, swapchainExtent.height };
            // Before anything reads where a body is drawn. A body takes the camera's setting on purpose: one time for both.
            AdvancePresentationLeans(entities, rf.Presentation,
                                     std::as_const(entities).GetResource<CameraRightingState>().Settings.Seconds,
                                     leansLog);
        }

        FrameUpdateContext update{
            .Config = config,
            .Runtime = *ctx.Runtime,
            .Input = *ctx.Input,
            .WallDeltaSeconds = static_cast<double>(rf.WallTime.Dt),
            .Presentation = rf.Presentation,
            .Entities = entities,
            .Partitions = zones.Logic,
        };
        engine.Schedule().RunFrameUpdate(update);

        (void)RunPresentationPhase(engine.Schedule(), config, *ctx.Runtime, entities, zones.Visible,
                                   presentedExtent);
        entities.GetResource<CameraRightingState>().ReportRefusals(rightingLog);

#ifdef SENCHA_ENABLE_UI
        engine.PublishWindowView();
        engine.PublishSimulationAuthority();
        engine.RefreshShellBindings();

        // Before the UI update below, so an entry chosen this frame shows in it.
        if (PauseMenu* menu = engine.TryPauseMenu(); menu != nullptr)
            UpdatePauseMenu(*menu, entities);

        // Again, after the platform pump's call: a menu opened or closed since
        // then frees or takes back the pointer in the frame it shows.
        engine.ApplyPointerCapture();

        // Explicitly after the game's frame-update systems, and explicitly not
        // by registering a system that happens to sort later. Host controllers
        // drain semantic actions, change state, and republish presentation
        // values in RunFrameUpdate; this applies what they published and lays
        // out. That is what makes an action taken this frame visible in this
        // frame rather than the next, and it is a guarantee the engine owes
        // rather than one a module could arrange for itself.
        if (UiService* ui = engine.TryUi(); ui != nullptr)
            ui->Update();
#endif

        AudioContext audio{
            .Config = config,
            .Runtime = *ctx.Runtime,
            .WallDeltaSeconds = static_cast<double>(rf.WallTime.Dt),
            .Presentation = rf.Presentation,
            .Entities = entities,
            .Partitions = zones.Audio,
        };
        engine.Schedule().RunAudio(audio);
    });

    driver.Register(FramePhase::EndFrame, [this, &engine, &config](PhaseContext& ctx) {
        const RuntimeFrameSnapshot& rf = ctx.Runtime->GetCurrentFrame();

        // PumpPlatform may request exit before lifecycle drain and frame-view
        // construction. That path has no simulation work to finalize.
        if (ctx.Zones == nullptr)
            return;

        const FrameZoneView& zones = *ctx.Zones;
        EndFrameContext endFrame{
            .Config = config,
            .Runtime = *ctx.Runtime,
            .Presentation = rf.Presentation,
            .Entities = *zones.Entities,
            .Partitions = zones.Logic,
            .LifecycleOnly = rf.LifecycleOnly,
        };
        engine.Schedule().RunEndFrame(endFrame);
        [[maybe_unused]] const TimingWorldCounts worldCounts = WorldCountsOf(*zones.Entities);
        ClearFrameRelocations(*zones.Entities);

        engine.World().EndFrameView();
        ctx.Zones = nullptr;

        if (!rf.LifecycleOnly)
            return;

        if (GraphicsState != nullptr)
        {
            TimingSampler::PushLifecycleFrame(
                engine.Timing(),
                rf,
                GraphicsState->Frames.PrimarySwapchain().GetState(),
                GraphicsState->Frames.PrimarySwapchain().GetRecreateCount(),
                worldCounts);
        }
    });
}

// The phases that need a window, a swapchain, or a renderer. Never registered
// when this process has no presentation services.
void Engine::RegisterPresentationFramePhases(Game& game)
{
    Engine& engine = *this;
    FrameDriver& driver = *FrameDriverInstance;

    auto& config = engine.Config();
    auto& windows = engine.Platform().Windows;
    auto& frames = engine.Graphics().Frames;
    auto& swapchain = frames.PrimarySwapchain();
    auto& renderer = engine.Graphics().MainRenderer;
    const SdlWindowService::WindowId windowId = windows.GetPrimaryWindowId();

#ifdef SENCHA_ENABLE_DEBUG_UI
    // Diagnostics sit at the top of the routing order for the same reason they
    // sit at the top of the z-order: the console has to be usable while looking
    // at whatever is underneath it.
    RouteEventsToDebugOverlay(engine, windowId);
#endif

#ifdef SENCHA_ENABLE_UI
    // Below diagnostics and above the application, matching the z-order: the
    // console has to be usable over a menu, and a menu over the game. Every
    // window's events are offered; each surface hears only its own window's.
    engine.PlatformEvents().AddConsumer(
        "authored_ui",
        [&engine](const SDL_Event& event) {
            UiService* ui = engine.TryUi();
            return ui != nullptr && ui->ProcessPlatformEvent(event);
        },
        [&engine](std::uint32_t window) {
            if (UiService* ui = engine.TryUi())
                ui->EndPointerGesture(window);
        });
#endif

    driver.Register(FramePhase::PumpPlatform, [&engine, &game, &config, &windows, windowId](PhaseContext& ctx) {
        SdlInputCapture::BeginFrame(*ctx.Input);

        // Pads already plugged in at launch send no connection event, so the
        // first frame is where they are picked up.
        SdlGamepadCapture* gamepads = engine.GetGamepadCapture();
        if (gamepads != nullptr && !ctx.Input->GamepadConnected && gamepads->OpenCount() == 0)
            gamepads->OpenConnected(*ctx.Input);

        // Router order is surface z-order, and the fold into the InputFrame
        // happens inside Route() before any of them is asked. See
        // PlatformEventRouter's header for why that order is not negotiable.
        const auto dispatch = [&](SDL_Event& event) {
            PlatformEventContext eventCtx{
                .Config = config,
                .Event = event,
                .WindowId = SdlEventWindowId(event),
            };
            if (engine.PlatformEvents().Route(event, *ctx.Input, gamepads))
                return true;
            game.OnPlatformEvent(eventCtx);
            return eventCtx.Handled;
        };

        SDL_Event event;
        while (SDL_PollEvent(&event))
        {
            windows.HandleEvent(event);

            for (SDL_Event release : engine.PlatformEvents().ReleasesMissedBefore(event))
                (void)dispatch(release);
            if (dispatch(event))
                continue;

            const std::uint32_t eventWindow = SdlEventWindowId(event);

            // The frame's lifecycle follows the primary; another window's
            // minimize or focus is its own presentation's business.
            if (eventWindow != 0 && eventWindow != windowId)
                continue;

            if (event.type == SDL_EVENT_WINDOW_MINIMIZED)
                ctx.Runtime->NotifyMinimized();
            else if (event.type == SDL_EVENT_WINDOW_RESTORED)
                ctx.Runtime->NotifyRestored(windows.GetExtent(windowId));
            else if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST)
                engine.SetPrimaryWindowFocused(false);
            else if (event.type == SDL_EVENT_WINDOW_FOCUS_GAINED)
                engine.SetPrimaryWindowFocused(true);
        }

#ifdef SENCHA_ENABLE_DEBUG_UI
        if (ImGuiDebugOverlay* overlay = engine.GetDebugOverlay())
            overlay->Input().EndEventPump();
#endif

        // After the events, so a focus change or an overlay opening this frame
        // releases the pointer this frame rather than after the game notices.
        engine.ApplyPointerCapture();

        // And after that, so a change applied just now is accounted for: the
        // displacement around a capture change is the cursor being teleported,
        // not the player turning. Held buttons and keys are left alone -- they
        // genuinely are where they are.
        if (engine.PointerCapture().ShouldDropPointerMotion())
            ctx.Input->DropPointerMotion();
        engine.PointerCapture().EndFrame();

#ifdef SENCHA_ENABLE_DEBUG_UI
        // Published, not compensated for. The snapshot keeps every keystroke
        // that happened; this is what tells a raw reader which of them were
        // typed into the console rather than aimed at the game.
        if (engine.DebugOverlayTakesInput())
        {
            ctx.Input->UiCapture.Keyboard = true;
            ctx.Input->UiCapture.Mouse = true;
        }
#endif
#ifdef SENCHA_ENABLE_UI
        // The same posture for authored UI: a field taking text, or a pointer
        // over a panel, reported rather than hidden.
        if (const UiService* ui = engine.TryUi(); ui != nullptr)
        {
            const UiInputCapture uiCapture = ui->Capture();
            ctx.Input->UiCapture.Keyboard |= uiCapture.Keyboard;
            ctx.Input->UiCapture.Mouse |= uiCapture.Mouse;
        }
#endif

        // Every graceful way out goes through the one gate, so a game that
        // wants to confirm, save or disconnect before exiting intercepts the
        // window button and Alt+F4 as well as its own menu. `QuitRequested` is
        // the raw platform fact -- SDL_EVENT_QUIT -- and is consumed here
        // rather than read by the frame loop, which now stops only on Running.
        if (windows.IsCloseRequested(windowId) || ctx.Input->QuitRequested)
        {
            ctx.Input->QuitRequested = false;
            engine.RequestExit(Engine::ExitSource::WindowClose);
        }
    });

    // A failed wait leaves the slot unwaited, so the Render phase's BeginFrame
    // meets the same failure and reports it.
    driver.Register(FramePhase::AwaitFrameSlot, [&frames](PhaseContext&) { (void)frames.AwaitFrameSlot(); });

    driver.Register(FramePhase::ResolveLifecycle, [&windows, &frames, windowId](PhaseContext& ctx) {
        WindowExtent resizedExtent;
        if (windows.ConsumeResize(windowId, &resizedExtent))
            ctx.Runtime->NotifyResize(resizedExtent);

        const SdlWindowService::WindowState* windowState = windows.GetState(windowId);
        if (windowState != nullptr && windowState->Minimized)
            ctx.Runtime->NotifyMinimized();

        ctx.Runtime->SetOtherPresentationLive(frames.AnySecondaryVisible());
    });

    driver.Register(FramePhase::RebuildGraphics, [&frames](PhaseContext& ctx) {
        if (ctx.Runtime->ShouldRebuildSwapchain())
        {
            const WindowExtent rebuildExtent = ctx.Runtime->GetDesiredSwapchainExtent();
            ctx.Runtime->BeginSwapchainRebuild();
            if (frames.RebuildPresentation(frames.PrimaryPresentation(), rebuildExtent))
                ctx.Runtime->CompleteSwapchainRebuild(rebuildExtent);
            else
                ctx.Runtime->FailSwapchainRebuild();
        }
        frames.RebuildStaleSecondaries();
    });

    driver.Register(FramePhase::ExtractRender, [&engine, &config](PhaseContext& ctx) {
        const ScheduleFrameWorkScope timing(engine.Schedule(), "ExtractRender");
        // Before any extraction or recording reads the bundle, so one frame
        // sees exactly one profile mode.
        engine.ApplyPendingRenderProfileMode();

        const FrameZoneView& zones = *ctx.Zones;
        ::World& entities = *zones.Entities;

        // Before propagation, so what is attached is composed onto the pose its
        // body is drawn at in this same pass.
        PlaceAttachments(entities, ctx.Runtime->GetCurrentFrame().Presentation.Alpha);
        PlaceBeams(entities, ctx.Runtime->GetSimulationClock(), ctx.Runtime->GetCurrentFrame().Presentation.Alpha);
        PlaceSpans(entities, ctx.Runtime->GetCurrentFrame().Presentation.Alpha);
        PresentAttachedLights(entities, ctx.Runtime->GetSimulationClock(),
                              ctx.Runtime->GetCurrentFrame().Presentation.Alpha);

        const PlatformServices* platform = engine.TryPlatform();
        const SdlWindow* window = platform != nullptr ? platform->Windows.GetPrimaryWindow() : nullptr;
        RenderExtractContext extract{
            .Config = config,
            .Runtime = *ctx.Runtime,
            .Presentation = ctx.Runtime->GetCurrentFrame().Presentation,
            .Entities = entities,
            .Partitions = zones.Visible,
            .PixelsPerDp = window != nullptr ? window->GetDisplayScale() : 1.0f,
        };
        RunExtractionPhase(engine.Schedule(), extract);

#ifdef SENCHA_ENABLE_UI
        // Records each surface into an immutable frame. No GPU work; the render
        // feature reads what this produced.
        if (UiService* ui = engine.TryUi(); ui != nullptr)
        {
            // The update that fed this extraction, reported here because the
            // scope set is reset at the top of this phase -- a span timed
            // during Update would be wiped before the frame record is taken.
            if (CpuScopeTimings* scopes = engine.Instrumentation().CpuScopes;
                scopes != nullptr)
            {
                scopes->Add(CpuScope::UiUpdate, ui->LastUpdateMilliseconds());
            }

            CpuScopeTimer timer(engine.Instrumentation().CpuScopes, CpuScope::UiExtract);
            ui->ExtractRender();
            if (engine.HasPresentation())
                engine.Graphics().MainRenderer.GetUiTextures().Queue(ui->TakeTextureChanges());
        }
#endif
    });

    driver.Register(FramePhase::Render, [&engine, &windows, windowId, &renderer, &frames, &swapchain](PhaseContext& ctx) {
        const ScheduleFrameWorkScope timing(engine.Schedule(), "Render");
        const RenderFrameResult renderResult = renderer.DrawFrameScheduled();
        if (renderResult == RenderFrameResult::SwapchainOutOfDate
            || renderResult == RenderFrameResult::SurfaceSuboptimal)
        {
            ctx.Runtime->SetSurfaceExtent(windows.GetExtent(windowId));
            ctx.Runtime->NotifySwapchainInvalidated();
        }
        else if (renderResult == RenderFrameResult::Failed)
        {
            // Not a request: a device that failed cannot be talked out of it,
            // and offering it to a confirmation dialog would be a hang.
            engine.StopImmediately();
        }

        TimingSampler::PushRenderFrame(
            engine.Timing(),
            ctx.Runtime->GetCurrentFrame(),
            renderer.GetLastTiming(),
            frames.GetLastTiming(),
            swapchain.GetState(),
            swapchain.GetRecreateCount(),
            renderResult,
            WorldCountsOf(engine.World().Entities()),
            engine.Instrumentation().GpuTimestamps,
            engine.Instrumentation().CpuScopes);
        // After the render phase, so pass-exit publishes are in the frame.
        engine.PushRenderStatsFrame();
    });
}
