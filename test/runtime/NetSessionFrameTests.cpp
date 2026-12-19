#include <gtest/gtest.h>

#include <app/Application.h>
#include <app/Engine.h>
#include <app/GameContexts.h>
#include <core/console/ConsoleService.h>
#include <net/NetSession.h>
#include <net/UdpTransport.h>
#include <world/RuntimeWorld.h>
#include <world/SimulationAuthority.h>
#include <SDL3/SDL.h>

#include <vector>

// The empty-session gate for the transport phase: two hosts, a real socket
// each, and a handshake that completes because the frame pumped it.
TEST(NetSessionFrame, TwoEnginesCompleteAHandshakeOverLoopback)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");

    // Transports before engines: the sessions the engines own reference them
    // through shutdown, where the engine says goodbye on the wire.
    UdpTransport hostTransport;
    UdpTransport clientTransport;

    EngineConfig hostConfig;
    hostConfig.Window.GraphicsApi = WindowGraphicsApi::None;
    hostConfig.Debug.ConsoleLogging = false;

    Engine hostEngine(hostConfig);
    ASSERT_TRUE(hostEngine.Initialize());

    NetSession* host = hostEngine.CreateNetSession(hostTransport);
    ASSERT_NE(host, nullptr);

    NetIdentity identity;
    identity.ModuleFingerprint = 1;
    identity.WorldIdentity = 2;
    identity.FixedTickRateMilliHz = 60000;
    ASSERT_TRUE(host->Host(0, identity));

    EngineConfig clientConfig = hostConfig;
    Engine clientEngine(clientConfig);
    ASSERT_TRUE(clientEngine.Initialize());

    NetSession* client = clientEngine.CreateNetSession(clientTransport);
    ASSERT_NE(client, nullptr);
    ASSERT_TRUE(client->Connect(host->LocalAddress(), identity));

    // Pumped through the sessions directly here: the phase wiring is asserted
    // separately below, and this half is about a real socket carrying a real
    // handshake between two independently constructed engines.
    for (int frame = 0; frame < 200 && !client->IsConnected(); ++frame)
    {
        const double now = frame * (1.0 / 60.0);
        (void)host->Pump(now);
        host->Flush(now);
        (void)client->Pump(now);
        client->Flush(now);
    }

    EXPECT_TRUE(client->IsConnected()) << "handshake did not complete over UDP";
    EXPECT_EQ(host->ConnectedPeers().size(), 1u);
    EXPECT_TRUE(client->LocalPeerId().IsValid());

    client->Disconnect("done");
    (void)host->Pump(100.0);
    EXPECT_EQ(host->ConnectedPeers().size(), 0u);
}

// Without a session the phases are one null check each, so a single-player
// frame is unchanged. This is the property that lets the phases be registered
// unconditionally.
TEST(NetSessionFrame, TheNetPhasesAreInertWithoutASession)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");

    EngineConfig config;
    config.Window.GraphicsApi = WindowGraphicsApi::None;
    config.Debug.ConsoleLogging = false;

    Engine engine(config);
    ASSERT_TRUE(engine.Initialize());
    EXPECT_EQ(engine.TryNet(), nullptr);
}

TEST(NetSessionFrame, ASessionIsDestroyedBeforeTheFrameLoopThatPumpsIt)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");

    EngineConfig config;
    config.Window.GraphicsApi = WindowGraphicsApi::None;
    config.Debug.ConsoleLogging = false;

    UdpTransport transport;
    {
        Engine engine(config);
        ASSERT_TRUE(engine.Initialize());
        ASSERT_NE(engine.CreateNetSession(transport), nullptr);
        // A second session must not replace the first silently.
        EXPECT_EQ(engine.CreateNetSession(transport), nullptr);
        engine.Shutdown();
        EXPECT_EQ(engine.TryNet(), nullptr);
    }
    // The transport outlives the engine here on purpose: the session holds a
    // reference to it, so tearing down in the other order is the use-after-free
    // this ordering exists to prevent.
    EXPECT_FALSE(transport.IsOpen());
}

namespace
{
    // Drives the test-owned host session from inside the client's frame, and
    // stops the loop once the handshake lands. The client's own session is
    // touched by nothing here: only PumpNet and FlushNet can advance it, which
    // is the whole point.
    struct HostPumpSystem
    {
        NetSession* Host = nullptr;
        NetSession* Client = nullptr;
        Engine* Owner = nullptr;
        int Frames = 0;
        // Frames to keep running after the handshake. A test that only watches
        // the handshake stops there; one that watches what admission set in
        // motion has to stay for it, because a map load stages off the frame
        // and commits at the async drain some frames later.
        int LingerFrames = 0;
        int FramesSinceConnected = 0;

        void FrameUpdate(FrameUpdateContext&)
        {
            ++Frames;
            const double now = Frames * (1.0 / 240.0);
            if (Host != nullptr)
            {
                (void)Host->Pump(now);
                Host->Flush(now);
            }
            const bool connected = Client != nullptr && Client->IsConnected();
            if (connected)
                ++FramesSinceConnected;
            const bool settled = connected && FramesSinceConnected > LingerFrames;
            if ((settled || Frames > 600) && Owner != nullptr)
                Owner->RequestExit();
        }
    };

    class FrameSessionClient final : public Game
    {
    public:
        FrameSessionClient(NetSession& host, const NetAddress& authority)
            : HostSession(host), Authority(authority) {}

        void OnConfigure(GameConfigureContext& ctx) override
        {
            ctx.Config.Window.GraphicsApi = WindowGraphicsApi::None;
            ctx.Config.Debug.ConsoleLogging = false;
            ctx.Config.Runtime.TargetFps = 2000.0;
        }

        void OnStart(GameStartupContext&) override
        {
            Session = GetEngine().CreateNetSession(Transport);
            if (Session != nullptr)
            {
                NetIdentity identity;
                identity.ModuleFingerprint = 7;
                identity.WorldIdentity = 9;
                identity.FixedTickRateMilliHz = 60000;
                Started = Session->Connect(Authority, identity);
            }
        }

        void OnRegisterSystems(SystemRegisterContext& ctx) override
        {
            HostPumpSystem& system = ctx.Schedule.Register<HostPumpSystem>();
            system.Host = &HostSession;
            system.Client = Session;
            system.Owner = &GetEngine();
        }

        void OnShutdown(GameShutdownContext&) override
        {
            Connected = Session != nullptr && Session->IsConnected();
        }

        NetSession& HostSession;
        NetAddress Authority;
        UdpTransport Transport;
        NetSession* Session = nullptr;
        bool Started = false;
        bool Connected = false;
    };
}

// The test that would have caught the phases being declared, defined, and never
// registered. Everything above drives Pump and Flush directly, so it passes
// whether or not the frame ever calls them; this one never touches the client's
// session, so the handshake can only complete if the frame pumped it.
TEST(NetSessionFrame, TheFramePhasesPumpTheSession)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");

    UdpTransport hostTransport;
    EngineConfig hostConfig;
    hostConfig.Window.GraphicsApi = WindowGraphicsApi::None;
    hostConfig.Debug.ConsoleLogging = false;

    Engine hostEngine(hostConfig);
    ASSERT_TRUE(hostEngine.Initialize());
    NetSession* host = hostEngine.CreateNetSession(hostTransport);
    ASSERT_NE(host, nullptr);

    NetIdentity identity;
    identity.ModuleFingerprint = 7;
    identity.WorldIdentity = 9;
    identity.FixedTickRateMilliHz = 60000;
    ASSERT_TRUE(host->Host(0, identity));

    Application app(0, nullptr);
    FrameSessionClient game(*host, host->LocalAddress());
    ASSERT_EQ(app.Run(game), 0);

    ASSERT_TRUE(game.Started) << "the client never opened a socket";
    EXPECT_TRUE(game.Connected)
        << "the frame phases did not pump the session";
    EXPECT_EQ(host->ConnectedPeers().size(), 1u);
}

//=============================================================================
// A client is told which world to load
//
// The frame's half of the admission. The session carries the name; these prove
// the frame acts on it exactly once, and does not act when it should not.
//
// Every one of these runs a real engine whose only route to the map handler is
// the admitted transition -- nothing here calls it directly, so a handler that
// was never invoked is a frame that never wired it.
//=============================================================================

namespace
{
    // Engine-owned fixture content (test/CMakeLists.txt, CookEngineFixtureContent).
    // The engine loads for real now, so the scene has to be one a game that
    // registers no components and no vocabulary can actually load -- which the
    // template's own levels, by design, are not.
    constexpr const char* kFixtureContentRoot = SENCHA_REPO_ROOT "/test/fixtures/content/assets";
    constexpr const char* kFixtureMap = "levels/box";

    // Counts play-zone attaches, which is what a load produces: a reload is
    // a detach and a second attach, and a refused load produces neither.
    struct ZoneAttachCounter
    {
        int* Attaches = nullptr;

        void ZoneResidency(ZoneResidencyContext& ctx)
        {
            for (const ZoneResidencyChange& change : ctx.Changes)
                if (change.Kind == ZoneResidencyChangeKind::Attached
                    && Attaches != nullptr)
                {
                    ++*Attaches;
                }
        }
    };

    // A client that really loads what it is told to. `Preloaded` stands in for
    // a process launched with `+map`: it runs the same console path before any
    // session exists.
    //
    // The map is a cooked fixture rather than a name a stub would accept,
    // because the engine loads it now -- a client that is told to load
    // something nonexistent records nothing, which is exactly what the failure
    // this covers would look like.
    class MapAnnouncementClient final : public Game
    {
    public:
        MapAnnouncementClient(NetSession& host, const NetAddress& authority,
                              std::string preloaded = {})
            : HostSession(host), Authority(authority),
              Preloaded(std::move(preloaded)) {}

        void OnConfigure(GameConfigureContext& ctx) override
        {
            ctx.Config.Window.GraphicsApi = WindowGraphicsApi::None;
            ctx.Config.Debug.ConsoleLogging = false;
            ctx.Config.Runtime.TargetFps = 2000.0;
            ctx.Config.Runtime.ContentRoots = { kFixtureContentRoot };
        }

        void OnStart(GameStartupContext&) override
        {
            // Deferred, because OnStart runs before the phase a map command
            // needs. That is the same route a `+map` launch argument takes:
            // held until the game is loaded, then run, and in either case done
            // long before a session exists.
            if (!Preloaded.empty())
            {
                (void)GetEngine().Console().ExecuteTokens(
                    { "map", Preloaded }, ConsoleValueSource{ "test" }, true);
            }

            Session = GetEngine().CreateNetSession(Transport);
            if (Session != nullptr)
            {
                NetIdentity identity;
                identity.ModuleFingerprint = 7;
                identity.WorldIdentity = 9;
                identity.FixedTickRateMilliHz = 60000;
                Started = Session->Connect(Authority, identity);
            }
        }

        void OnRegisterSystems(SystemRegisterContext& ctx) override
        {
            HostPumpSystem& system = ctx.Schedule.Register<HostPumpSystem>();
            system.Host = &HostSession;
            system.Client = Session;
            system.Owner = &GetEngine();
            // Long enough for a staged scene load to reach the async drain.
            system.LingerFrames = 240;
            ctx.Schedule.Register<ZoneAttachCounter>().Attaches = &Loads;
        }

        void OnShutdown(GameShutdownContext&) override
        {
            Connected = Session != nullptr && Session->IsConnected();
            if (const std::optional<LevelReference>& loaded = GetEngine().Level().Loaded())
                CurrentMap = loaded->Name;
        }

        NetSession& HostSession;
        NetAddress Authority;
        std::string Preloaded;
        UdpTransport Transport;
        NetSession* Session = nullptr;
        bool Started = false;
        bool Connected = false;
        // Play-zone attaches: one per level actually loaded.
        int Loads = 0;
        std::string CurrentMap;
    };

    // A host session outside any engine, so a client engine's frame is the only
    // thing under test.
    struct StandaloneHost
    {
        UdpTransport Transport;
        NetSession Session{ Transport };

        bool Start(std::string_view announced)
        {
            NetIdentity identity;
            identity.ModuleFingerprint = 7;
            identity.WorldIdentity = 9;
            identity.FixedTickRateMilliHz = 60000;
            if (!Session.Host(0, identity))
                return false;
            Session.SetAnnouncedMap(announced);
            return true;
        }
    };
}

TEST(NetSessionFrame, AJoiningClientLoadsTheWorldItWasAdmittedTo)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");

    StandaloneHost host;
    ASSERT_TRUE(host.Start(kFixtureMap));

    Application app(0, nullptr);
    MapAnnouncementClient game(host.Session, host.Session.LocalAddress());
    ASSERT_EQ(app.Run(game), 0);

    ASSERT_TRUE(game.Connected) << "the handshake never completed";
    EXPECT_EQ(game.Loads, 1)
        << "a client joined a session and was never told what to load, so it "
           "renders an empty world and feels the authority's geometry through "
           "reconciliation instead";
    EXPECT_EQ(game.CurrentMap, kFixtureMap)
        << "the map was loaded without being recorded, so nothing downstream "
           "knows which world this process is in";
}

// A process launched with the right map already has it. Loading it again would
// tear down a world for no reason.
TEST(NetSessionFrame, AClientAlreadyInTheRightWorldDoesNotReloadIt)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");

    StandaloneHost host;
    ASSERT_TRUE(host.Start(kFixtureMap));

    Application app(0, nullptr);
    MapAnnouncementClient game(host.Session, host.Session.LocalAddress(),
                               kFixtureMap);
    ASSERT_EQ(app.Run(game), 0);

    ASSERT_TRUE(game.Connected);
    EXPECT_EQ(game.Loads, 1) << "the announced map was loaded a second time";
    EXPECT_EQ(game.CurrentMap, kFixtureMap);
}

// A disagreement is reported and nothing else. Whether content mismatch should
// end a session is the identity gate's question, decided at the handshake.
TEST(NetSessionFrame, AClientInADifferentWorldIsNotQuietlyMoved)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");

    StandaloneHost host;
    ASSERT_TRUE(host.Start("levels/elsewhere"));

    Application app(0, nullptr);
    MapAnnouncementClient game(host.Session, host.Session.LocalAddress(),
                               kFixtureMap);
    ASSERT_EQ(app.Run(game), 0);

    ASSERT_TRUE(game.Connected) << "a content disagreement ended the session";
    EXPECT_EQ(game.Loads, 1)
        << "the client's own world was replaced out from under it";
    EXPECT_EQ(game.CurrentMap, kFixtureMap);
}

// The recorded gap: an authority that had nothing loaded when this peer joined
// never tells it later. Pinned so that changing it is a decision rather than an
// accident.
TEST(NetSessionFrame, AnAuthorityWithNoWorldLeavesTheClientAsItWas)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");

    StandaloneHost host;
    ASSERT_TRUE(host.Start(""));

    Application app(0, nullptr);
    MapAnnouncementClient game(host.Session, host.Session.LocalAddress());
    ASSERT_EQ(app.Run(game), 0);

    ASSERT_TRUE(game.Connected);
    EXPECT_EQ(game.Loads, 0);
    EXPECT_TRUE(game.CurrentMap.empty());
}

namespace
{
    // The inverse rig: the engine under test is the authority, and the client
    // is a bare session driven by hand. Nothing here tells the session what map
    // is loaded -- only the frame can, which is what makes this a test of the
    // frame rather than of the setter.
    struct ClientPumpSystem
    {
        NetSession* Client = nullptr;
        Engine* Owner = nullptr;
        int Frames = 0;

        void FrameUpdate(FrameUpdateContext&)
        {
            ++Frames;
            const double now = Frames * (1.0 / 240.0);
            if (Client != nullptr)
            {
                (void)Client->Pump(now);
                Client->Flush(now);
            }
            const bool connected = Client != nullptr && Client->IsConnected();
            if ((connected || Frames > 600) && Owner != nullptr)
                Owner->RequestExit();
        }
    };

    class AnnouncingHostGame final : public Game
    {
    public:
        AnnouncingHostGame(NetSession& client, UdpTransport& clientTransport)
            : ClientSession(client), ClientTransport(clientTransport) {}

        void OnConfigure(GameConfigureContext& ctx) override
        {
            ctx.Config.Window.GraphicsApi = WindowGraphicsApi::None;
            ctx.Config.Debug.ConsoleLogging = false;
            ctx.Config.Runtime.TargetFps = 2000.0;
            ctx.Config.Runtime.ContentRoots = { kFixtureContentRoot };
        }

        void OnStart(GameStartupContext&) override
        {
            (void)GetEngine().Console().ExecuteTokens(
                { "map", kFixtureMap }, ConsoleValueSource{ "test" }, true);

            Session = GetEngine().CreateNetSession(Transport);
            if (Session == nullptr)
                return;
            NetIdentity identity;
            identity.ModuleFingerprint = 7;
            identity.WorldIdentity = 9;
            identity.FixedTickRateMilliHz = 60000;
            Started = Session->Host(0, identity);
            if (Started)
            {
                Dialed = ClientSession.Connect(Session->LocalAddress(), identity);
            }
        }

        void OnRegisterSystems(SystemRegisterContext& ctx) override
        {
            ClientPumpSystem& system = ctx.Schedule.Register<ClientPumpSystem>();
            system.Client = &ClientSession;
            system.Owner = &GetEngine();
        }

        NetSession& ClientSession;
        UdpTransport& ClientTransport;
        UdpTransport Transport;
        NetSession* Session = nullptr;
        bool Started = false;
        bool Dialed = false;
    };
}

// The host half. A session does not read the console -- the frame hands it the
// map, and if it stops doing that every client joins uninformed while every
// test that sets the name by hand keeps passing.
TEST(NetSessionFrame, AHostFrameTellsItsSessionWhichWorldIsLoaded)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");

    UdpTransport clientTransport;
    NetSession client(clientTransport);

    Application app(0, nullptr);
    AnnouncingHostGame game(client, clientTransport);
    ASSERT_EQ(app.Run(game), 0);

    ASSERT_TRUE(game.Started) << "the host never bound";
    ASSERT_TRUE(game.Dialed) << "the hand-driven client never opened a socket";
    EXPECT_TRUE(client.IsConnected());
    EXPECT_EQ(client.AnnouncedMap(), kFixtureMap)
        << "the host's frame never told its session what it had loaded, so "
           "every joining client is admitted knowing nothing";
}

namespace
{
    struct AuthorityAnswer
    {
        bool WorldAuthoritative = true;
        ConsoleAuthorityPolicy Console;
    };

    struct ConnectMidFrameSystem
    {
        Engine* Owner = nullptr;
        std::vector<AuthorityAnswer>* Answers = nullptr;

        void FrameUpdate(FrameUpdateContext&)
        {
            const auto answer = [this] {
                return AuthorityAnswer{
                    .WorldAuthoritative = IsSimulationAuthority(Owner->World().Entities()),
                    .Console = Owner->Console().Registry().AuthorityPolicy(),
                };
            };
            Answers->push_back(answer());
            (void)Owner->Console().ExecuteLine("connect 127.0.0.1:9");
            Answers->push_back(answer());
            (void)Owner->Console().ExecuteLine("disconnect");
            Answers->push_back(answer());
            Owner->RequestExit();
        }
    };

    class ConnectMidFrameGame final : public Game
    {
    public:
        void OnConfigure(GameConfigureContext& ctx) override
        {
            ctx.Config.Window.GraphicsApi = WindowGraphicsApi::None;
            ctx.Config.Debug.ConsoleLogging = false;
        }

        void OnRegisterSystems(SystemRegisterContext& ctx) override
        {
            ConnectMidFrameSystem& system = ctx.Schedule.Register<ConnectMidFrameSystem>();
            system.Owner = &GetEngine();
            system.Answers = &Answers;
        }

        std::vector<AuthorityAnswer> Answers;
    };
}

TEST(NetSessionFrame, TheConsoleAndTheWorldAgreeOnAuthorityTheMomentTheRoleChanges)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");

    Application app(0, nullptr);
    ConnectMidFrameGame game;
    ASSERT_EQ(app.Run(game), 0);
    ASSERT_EQ(game.Answers.size(), 3u);

    const AuthorityAnswer& alone = game.Answers[0];
    EXPECT_TRUE(alone.WorldAuthoritative);
    EXPECT_FALSE(alone.Console.InSession);

    const AuthorityAnswer& joining = game.Answers[1];
    EXPECT_FALSE(joining.WorldAuthoritative) << "a client still believes it decides";
    EXPECT_TRUE(joining.Console.InSession) << "the console still thinks there is no session";
    EXPECT_FALSE(joining.Console.HasAuthority);

    const AuthorityAnswer& left = game.Answers[2];
    EXPECT_TRUE(left.WorldAuthoritative);
    EXPECT_FALSE(left.Console.InSession);
}

namespace
{
    // Runs until the simulation has advanced, or long enough to say it will not.
    struct StopOnceTicking
    {
        Engine* Host = nullptr;
        int Frames = 0;
        int Ticks = 0;

        void FixedLogic(FixedLogicContext&) { ++Ticks; }
        void FrameUpdate(FrameUpdateContext&)
        {
            ++Frames;
            if (Ticks >= 3 || Frames >= 400)
                Host->RequestExit();
        }
    };

    // Hosts a session with its pause menu up from the first frame.
    class PausedHost final : public Game
    {
    public:
        void OnConfigure(GameConfigureContext& ctx) override
        {
            ctx.Config.Window.GraphicsApi = WindowGraphicsApi::None;
            ctx.Config.Debug.ConsoleLogging = false;
            ctx.Config.Runtime.TargetFps = 1000.0;
        }

        void OnStart(GameStartupContext&) override
        {
            NetSession* session = GetEngine().CreateNetSession(Transport);
            Hosting = session != nullptr && session->Host(0, NetIdentity{ .FixedTickRateMilliHz = 60000 });
            GetEngine().Pause().Request(PauseSource::Shell, PauseRequest::SuspendSimulation);
        }

        void OnRegisterSystems(SystemRegisterContext& ctx) override
        {
            Counter = &ctx.Schedule.Register<StopOnceTicking>();
            Counter->Host = &GetEngine();
        }

        void OnShutdown(GameShutdownContext&) override { Ticks = Counter->Ticks; }

        UdpTransport Transport;
        StopOnceTicking* Counter = nullptr;
        bool Hosting = false;
        int Ticks = 0;
    };
}

TEST(NetSessionFrame, APausedHostKeepsSimulatingForItsSession)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    PausedHost game;
    Application app(0, nullptr);
    ASSERT_EQ(app.Run(game), 0);
    ASSERT_TRUE(game.Hosting);
    EXPECT_GE(game.Ticks, 3) << "a menu on the host froze the match";
}
