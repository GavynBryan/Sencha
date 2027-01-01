#include <gtest/gtest.h>

#include <app/Application.h>
#include <app/Engine.h>
#include <app/EngineVocabulary.h>
#include <app/GameContexts.h>
#include <app/RuntimeContent.h>
#include <assets/data/DataAssetCache.h>
#include <assets/data/DataAssetTypeRegistry.h>
#include <assets/runtime/RuntimeAssets.h>
#include <authored/AuthoredEventDispatcher.h>
#include <authored/AuthoredValue.h>
#include <authored/VerbBinding.h>
#include <authored/VerbDispatcher.h>
#include <authored/VerbRegistry.h>
#include <authored/WorldVocabulary.h>
#include <core/json/JsonParser.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <logic/graph/LogicGraph.h>
#include <logic/graph/LogicGraphDesc.h>
#include <logic/graph/LogicGraphSystem.h>
#include <logic/steps/LogicSignal.h>
#include <net/NetChannel.h>
#include <net/NetCosmeticRelay.h>
#include <net/NetCosmeticVerb.h>
#include <net/NetReplicationComponents.h>
#include <net/NetSession.h>
#include <net/UdpTransport.h>
#include <world/RuntimeWorld.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/transform/TransformComponents.h>

#include <SDL3/SDL.h>

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The frame's half of what content shows on other machines: a hosting engine sends what its content started, what it
// holds and how far its graphs have got, and a client engine runs, holds and follows what arrives. The other machine is
// a bare session the test owns.

namespace
{
constexpr int kLingerFrames = 120;

NetIdentity SharedIdentity()
{
    return NetIdentity{ .ModuleFingerprint = 7, .WorldIdentity = 9, .FixedTickRateMilliHz = 60000 };
}

bool IsOf(NetPayloadKind kind, const std::vector<std::byte>& payload)
{
    return !payload.empty() && static_cast<NetPayloadKind>(payload[0]) == kind;
}

struct FlashCounter
{
    int Flashes = 0;
    VerbAdmission Invoke(const VerbInvocation&)
    {
        ++Flashes;
        return VerbAdmission::Accepted;
    }
};

class RelayGame : public Game
{
public:
    explicit RelayGame(NetSession& other)
        : Other(other)
    {
    }

    struct OtherMachine
    {
        RelayGame* Owner = nullptr;
        void FixedLogic(FixedLogicContext& ctx) { Owner->OnTick(ctx.Entities, ctx.Time.TickIndex); }
        void FrameUpdate(FrameUpdateContext&) { Owner->OnFrame(); }
    };

    void OnConfigure(GameConfigureContext& ctx) override
    {
        ctx.Config.Window.GraphicsApi = WindowGraphicsApi::None;
        ctx.Config.Debug.ConsoleLogging = false;
        // Slow enough that the frames spent joined hold many ticks.
        ctx.Config.Runtime.TargetFps = 500.0;
        ctx.Config.Runtime.FixedTickRate = 120.0;
    }

    void OnRegisterVocabulary(World& world) override
    {
        VerbDefinition flash;
        flash.Name = "test.flash";
        flash.Scope = AuthoredScope::Cosmetic;
        flash.Prediction = AuthoredPrediction::Presentation;
        DataFieldSchema target = MakeDataField(DataFieldKind::Optional, "target", "Target");
        target.Required = false;
        target.Children.push_back(MakeDataField(DataFieldKind::Entity, "target", "Target"));
        flash.Arguments.Children.push_back(std::move(target));
        VerbRegistrationScope scope(*FindVerbRegistry(world), "test");
        (void)scope.Declare(std::move(flash));
        EXPECT_TRUE(scope.Commit());
    }

    void OnStart(GameStartupContext&) override
    {
        VerbDispatcher& verbs = *GetEngine().TryVerbs();
        Token = verbs.Bind(verbs.Registry().Find("test.flash"), Counter);
        Session = GetEngine().CreateNetSession(Transport);
        ASSERT_NE(Session, nullptr);
        Join();
    }

    void OnRegisterSystems(SystemRegisterContext& ctx) override
    {
        ctx.Schedule.Register<OtherMachine>().Owner = this;
    }

    void OnShutdown(GameShutdownContext&) override
    {
        Received = GetEngine().Cosmetics().Received();
        Token.Reset();
    }

    virtual void Join() = 0;
    virtual void OnTick(World&, std::uint64_t) {}
    virtual void OnJoined() {}

    void OnFrame()
    {
        const double now = ++Frames / 60.0;
        for (NetSession::Delivery& delivery : Other.Pump(now))
            if (IsOf(Wanted, delivery.Payload))
                Arrived.push_back(std::move(delivery.Payload));
        Other.Flush(now);
        const NetSession& client = Session->Role() == NetSessionRole::Client ? *Session : Other;
        if (client.IsConnected() && JoinedFrames++ == 0)
            OnJoined();
        if (JoinedFrames > kLingerFrames || Frames > 2000)
            GetEngine().RequestExit();
    }

    NetSession& Other;
    // What is kept of what the other machine receives.
    NetPayloadKind Wanted = NetPayloadKind::CosmeticVerb;
    UdpTransport Transport;
    NetSession* Session = nullptr;
    FlashCounter Counter;
    VerbBindingToken Token;
    std::vector<std::vector<std::byte>> Arrived;
    NetCosmeticRelay::ReceivedTotals Received;
    int Frames = 0;
    int JoinedFrames = 0;
};

// What a machine is asked to play with audio.play, in place of its speakers.
struct SoundListener
{
    int Played = 0;
    EntityId Target;
    AuthoredVectorValue Point;

    VerbAdmission Invoke(const VerbInvocation& invocation)
    {
        ++Played;
        (void)invocation.Arguments->TryGetEntity(1, Target);
        (void)invocation.Arguments->TryGetVector(2, Point);
        return VerbAdmission::Accepted;
    }
};

class HostGame : public RelayGame
{
public:
    using RelayGame::RelayGame;

    void Join() override
    {
        GetEngine().Replication().SetPublishInterval(1);
        ASSERT_TRUE(Session->Host(0, SharedIdentity()));
        ASSERT_TRUE(Other.Connect(Session->LocalAddress(), SharedIdentity()));
    }

    // As content the authority runs alone does.
    void Run(std::string_view verb, AuthoredArguments arguments, std::uint64_t tick)
    {
        VerbDispatcher& verbs = *GetEngine().TryVerbs();
        EXPECT_TRUE(verbs.Invoke(BindingOf(verb, std::move(arguments)), {}, { .Tick = tick, .RelayToPeers = true })
                        .Accepted());
    }

    CompiledVerbBinding BindingOf(std::string_view verb, AuthoredArguments arguments)
    {
        const VerbRegistry& verbs = GetEngine().TryVerbs()->Registry();
        CompiledVerbBinding binding;
        binding.Catalog = verbs.Catalog();
        binding.Verb = verbs.Find(verb);
        binding.Revision = verbs.Revision(binding.Verb);
        binding.Constants = std::move(arguments);
        return binding;
    }
};

class HostingGame final : public HostGame
{
public:
    using HostGame::HostGame;

    // A flash of nothing in particular, then one of a spawned entity in the tick that ends it.
    void OnTick(World& world, std::uint64_t tick) override
    {
        if (JoinedFrames == 0 || Flashed == 2)
            return;
        if (Flashed == 0)
        {
            Flash({}, tick);
            Spawned = world.CreateEntity();
            world.AddComponent<LocalTransform>(Spawned, LocalTransform{});
            world.AddComponent<NetReplicated>(Spawned, NetReplicated{});
        }
        else if (GetEngine().Replication().AuthorityEntities().TryFind(Spawned).IsValid())
        {
            Flash(AuthoredValue::Entity(Spawned), tick);
            world.DestroyEntity(Spawned);
        }
    }

    void Flash(AuthoredValue target, std::uint64_t tick)
    {
        ++Flashed;
        AuthoredArguments arguments(1);
        arguments.Set(0, std::move(target));
        Run("test.flash", std::move(arguments), tick);
    }

    EntityId Spawned;
    int Flashed = 0;
};

// Plays one sound, at a point, on an entity no other machine is ever told of.
class UnreplicatedSoundGame final : public HostGame
{
public:
    using HostGame::HostGame;

    void OnShutdown(GameShutdownContext& ctx) override
    {
        Lost = GetEngine().Cosmetics().Sent().Lost();
        HostGame::OnShutdown(ctx);
    }

    void OnTick(World& world, std::uint64_t tick) override
    {
        if (JoinedFrames == 0 || Played)
            return;
        Played = true;
        AuthoredArguments play(5);
        play.Set(0, AuthoredValue::DataAsset({ .Type = AssetType::Data, .Path = "asset://clang.sdata" }));
        play.Set(1, AuthoredValue::Entity(world.CreateEntity()));
        play.Set(2, AuthoredValue::Vector({ { 1.0, 2.0, 3.0 }, 3 }));
        play.Set(3, AuthoredValue::Float(1.0));
        Run("audio.play", std::move(play), tick);
    }

    bool Played = false;
    std::uint64_t Lost = 0;
};

// Holds the weather from the first tick, and lets go once the other machine has been told of it.
class HoldingGame final : public HostGame
{
public:
    explicit HoldingGame(NetSession& other)
        : HostGame(other)
    {
        Wanted = NetPayloadKind::LastingFacts;
    }

    void OnTick(World& world, std::uint64_t tick) override
    {
        VerbDispatcher& verbs = *GetEngine().TryVerbs();
        const VerbInvocationSource source{ .Tick = tick, .RelayToPeers = true };
        if (!Owner.IsSet())
        {
            Owner = { .Entity = world.CreateEntity(), .Key = 1 };
            AuthoredArguments rain(5);
            rain.Set(0, AuthoredValue::DataAsset({ .Type = AssetType::Data, .Path = "asset://rain.sdata" }));
            rain.Set(3, AuthoredValue::Float(1.0));
            Rain = BindingOf("audio.loop", std::move(rain));
            EXPECT_TRUE(verbs.AcquireLease(Rain, {}, Owner, source).Accepted());
        }
        else if (Arrived.size() == 1 && verbs.IsHeld(Rain.Verb, Owner))
            (void)verbs.ReleaseLease(Rain.Verb, Owner, source);
    }

    CompiledVerbBinding Rain;
    LeaseOwner Owner;
};

// Joins a machine that holds something, and leaves while it is still held.
class ShowingGame final : public RelayGame
{
public:
    ShowingGame(NetSession& host, std::vector<std::byte> payload)
        : RelayGame(host)
        , Payload(std::move(payload))
    {
    }

    void Join() override { ASSERT_TRUE(Session->Connect(Other.LocalAddress(), SharedIdentity())); }
    void OnJoined() override
    {
        VerbDispatcher& verbs = *GetEngine().TryVerbs();
        LoopToken = verbs.Bind(verbs.Registry().Find("audio.loop"), *this);
        Other.Broadcast(NetChannelKind::ReliableOrdered, Payload);
    }
    void OnTick(World&, std::uint64_t) override
    {
        if (Showing && ++TicksShown == 10)
            Session->Disconnect("left");
        else if (!Showing && TicksShown >= 10)
            GetEngine().RequestExit();
    }
    void OnShutdown(GameShutdownContext& ctx) override
    {
        LoopToken.Reset();
        RelayGame::OnShutdown(ctx);
    }

    VerbAdmission Invoke(const VerbInvocation& invocation)
    {
        Showing = invocation.Step == LeaseStep::Acquire;
        TimesTaken += Showing ? 1 : 0;
        return VerbAdmission::Accepted;
    }

    std::vector<std::byte> Payload;
    VerbBindingToken LoopToken;
    bool Showing = false;
    int TimesTaken = 0;
    int TicksShown = 0;
};

constexpr PersistentEntityId kGraphIdentity{ 0x10 };

// A graph that goes on once it is signalled, on an entity every machine's level has.
EntityId PlaceSignalledGraph(Engine& engine)
{
    constexpr std::string_view kGraph = R"({"states": [
        {"key": "waiting", "steps": [{"key": "begin", "on_enter": true, "next": "told"},
                                     {"key": "told", "wait_for": "logic.signalled", "next": "on"},
                                     {"key": "on", "go_to": "signalled"}]},
        {"key": "signalled", "steps": [{"key": "begin", "on_enter": true, "next": "long"},
                                       {"key": "long", "wait": 1000}]}]})";
    RuntimeAssets& assets = engine.Content().Assets();
    const DataAssetCompileResult read = assets.DataTypes.Find(kLogicGraphType)->Compile(*JsonParse(kGraph));
    EXPECT_NE(read.Value, nullptr) << read.Error;
    World& world = engine.World().Entities();
    const EntityId placed = world.CreateEntity();
    world.AddComponent<PersistentIdComponent>(placed, PersistentIdComponent{ kGraphIdentity });
    world.AddComponent<LogicGraph>(
        placed, LogicGraph{ .Graph = assets.DataAssets.Register("asset://graphs/signalled.sdata",
                                                                std::string(kLogicGraphType), read.Value) });
    return placed;
}

std::string StateOfGraph(Engine& engine, EntityId entity)
{
    const LogicGraphRun* run = engine.Schedule().Get<LogicGraphSystem>()->RunOf(entity);
    const bool inAState = run != nullptr && run->IsStarted() && run->Parts.front().State != kNoLogicState;
    return inAState ? run->StateOf(run->Parts.front()).Key : "";
}

class SignallingGame final : public HostGame
{
public:
    explicit SignallingGame(NetSession& other)
        : HostGame(other)
    {
        Wanted = NetPayloadKind::LastingFacts;
    }

    void OnStart(GameStartupContext& ctx) override
    {
        HostGame::OnStart(ctx);
        Graph = PlaceSignalledGraph(GetEngine());
        Signal = *GetEngine().World().Entities().GetResource<GameplayTagRegistry>().RegisterTag("Test.Signal");
    }

    void OnTick(World&, std::uint64_t) override
    {
        if (!Signalled)
            Signalled = GetEngine().TryAuthoredEvents()->Announce(Graph, LogicSignalled{ .Signal = Signal }).Admitted > 0;
        Reached = StateOfGraph(GetEngine(), Graph);
    }

    EntityId Graph;
    GameplayTagId Signal;
    bool Signalled = false;
    std::string Reached;
};

class FollowingGame final : public RelayGame
{
public:
    FollowingGame(NetSession& host, std::vector<std::byte> payload)
        : RelayGame(host)
        , Payload(std::move(payload))
    {
    }

    void OnStart(GameStartupContext& ctx) override
    {
        RelayGame::OnStart(ctx);
        Graph = PlaceSignalledGraph(GetEngine());
    }
    void Join() override { ASSERT_TRUE(Session->Connect(Other.LocalAddress(), SharedIdentity())); }
    void OnJoined() override { Other.Broadcast(NetChannelKind::ReliableOrdered, Payload); }
    void OnTick(World&, std::uint64_t) override { Reached = StateOfGraph(GetEngine(), Graph); }

    std::vector<std::byte> Payload;
    EntityId Graph;
    std::string Reached;
};

class JoiningGame final : public RelayGame
{
public:
    JoiningGame(NetSession& host, std::vector<std::byte> payload)
        : RelayGame(host)
        , Payload(std::move(payload))
    {
    }

    void OnShutdown(GameShutdownContext& ctx) override
    {
        SoundToken.Reset();
        RelayGame::OnShutdown(ctx);
    }

    void Join() override { ASSERT_TRUE(Session->Connect(Other.LocalAddress(), SharedIdentity())); }
    void OnJoined() override
    {
        VerbDispatcher& verbs = *GetEngine().TryVerbs();
        SoundToken = verbs.Bind(verbs.Registry().Find("audio.play"), Heard);
        Other.Broadcast(NetChannelKind::ReliableOrdered, Payload);
    }

    std::vector<std::byte> Payload;
    SoundListener Heard;
    VerbBindingToken SoundToken;
};
} // namespace

TEST(CosmeticRelayFrame, AHostSendsWhatItsContentStartedAndAClientRunsItOnce)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    std::vector<std::byte> payload;
    {
        UdpTransport transport;
        NetSession client(transport);
        HostingGame game(client);
        Application app(0, nullptr);
        ASSERT_EQ(app.Run(game), 0);
        ASSERT_EQ(game.Flashed, 2) << "the other machine never joined, or the entity was never published";
        EXPECT_EQ(game.Counter.Flashes, 2);
        ASSERT_EQ(game.Arrived.size(), 2u) << "the flash of what died that tick goes before the snapshot forgets it";
        payload = game.Arrived.front();
    }

    UdpTransport transport;
    NetSession host(transport);
    ASSERT_TRUE(host.Host(0, SharedIdentity()));
    JoiningGame game(host, payload);
    Application app(0, nullptr);
    ASSERT_EQ(app.Run(game), 0);
    EXPECT_EQ(game.Counter.Flashes, 1);
    EXPECT_EQ(game.Received.Run, 1u);
}

TEST(CosmeticRelayFrame, ASoundAtAPointOnAnEntityNoOtherMachineIsToldOfIsHeardThereWithoutTheEntity)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    std::vector<std::byte> payload;
    {
        UdpTransport transport;
        NetSession client(transport);
        UnreplicatedSoundGame game(client);
        Application app(0, nullptr);
        ASSERT_EQ(app.Run(game), 0);
        ASSERT_TRUE(game.Played) << "the other machine never joined";
        EXPECT_EQ(game.Lost, 0u);
        ASSERT_EQ(game.Arrived.size(), 1u);
        payload = game.Arrived.front();
    }

    UdpTransport transport;
    NetSession host(transport);
    ASSERT_TRUE(host.Host(0, SharedIdentity()));
    JoiningGame game(host, payload);
    Application app(0, nullptr);
    ASSERT_EQ(app.Run(game), 0);
    ASSERT_EQ(game.Heard.Played, 1);
    EXPECT_FALSE(game.Heard.Target.IsValid());
    EXPECT_EQ(game.Heard.Point.Components[1], 2.0);
}

TEST(CosmeticRelayFrame, AHostTellsWhatItsContentHoldsAndAClientHoldsItUntilItLeaves)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    std::vector<std::byte> payload;
    {
        UdpTransport transport;
        NetSession client(transport);
        HoldingGame game(client);
        Application app(0, nullptr);
        ASSERT_EQ(app.Run(game), 0);
        ASSERT_EQ(game.Arrived.size(), 2u) << "told once when it joined, and once that it is over";
        payload = game.Arrived.front();
    }

    UdpTransport transport;
    NetSession host(transport);
    ASSERT_TRUE(host.Host(0, SharedIdentity()));
    ShowingGame game(host, payload);
    Application app(0, nullptr);
    ASSERT_EQ(app.Run(game), 0);
    EXPECT_EQ(game.TimesTaken, 1);
    EXPECT_GE(game.TicksShown, 10);
    EXPECT_FALSE(game.Showing) << "what a machine was told goes with the session";
}

TEST(CosmeticRelayFrame, AHostTellsHowFarItsGraphHasGotAndAClientsOwnIsAsFar)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    std::vector<std::byte> payload;
    {
        UdpTransport transport;
        NetSession client(transport);
        SignallingGame game(client);
        Application app(0, nullptr);
        ASSERT_EQ(app.Run(game), 0);
        ASSERT_EQ(game.Reached, "signalled");
        ASSERT_FALSE(game.Arrived.empty());
        payload = game.Arrived.back();
    }

    UdpTransport transport;
    NetSession host(transport);
    ASSERT_TRUE(host.Host(0, SharedIdentity()));
    FollowingGame game(host, payload);
    Application app(0, nullptr);
    ASSERT_EQ(app.Run(game), 0);
    EXPECT_EQ(game.Reached, "signalled") << "nobody signalled this machine's own";
}

TEST(CosmeticRelayVocabulary, WhateverIsShownOnAnEntityForAsLongAsItIsHeldSaysWhichEntityThatIs)
{
    World world;
    InstallAuthoredVocabulary(world);
    ASSERT_TRUE(InstallEngineVocabulary(world));
    const VerbRegistry& verbs = *FindVerbRegistry(world);
    for (const char* name : { "audio.loop", "vfx.attach", "presentation.attach", "presentation.light", "camera.shake.hold",
                              "camera.fov_scale.hold" })
    {
        const VerbDefinition* verb = verbs.Get(verbs.Find(name));
        ASSERT_NE(verb, nullptr) << name;
        ASSERT_TRUE(verb->HeldOn.has_value()) << name;
        const DataFieldSchema& field = verb->Arguments.Children[*verb->HeldOn];
        EXPECT_TRUE(field.Key == "target" || field.Key == "subject") << name << ": " << field.Key;
    }
}

TEST(CosmeticRelayVocabulary, ACameraEffectForOneThingsViewIsNeverSentAsOneForEveryView)
{
    World world;
    InstallAuthoredVocabulary(world);
    ASSERT_TRUE(InstallEngineVocabulary(world));
    const VerbRegistry& verbs = *FindVerbRegistry(world);
    const auto encodeNaming = [&](std::string_view verb, std::size_t entityArgument) {
        const VerbDefinition& definition = *verbs.Get(verbs.Find(verb));
        AuthoredArguments arguments(definition.Arguments.Children.size());
        arguments.Set(entityArgument, AuthoredValue::Entity(EntityId{ 1, 1 }));
        std::array<std::byte, 1024> bytes;
        NetWriter writer(bytes);
        return NetEncodeCosmeticVerb(definition, arguments, {}, { .WillBeNamed = [](EntityId) { return false; } }, writer);
    };
    EXPECT_EQ(encodeNaming("camera.shake", 2), NetEncodeResult::Unsendable);
    EXPECT_EQ(encodeNaming("camera.fov_scale", 4), NetEncodeResult::Unsendable);
    EXPECT_EQ(encodeNaming("audio.play", 1), NetEncodeResult::Ok) << "a sound is still heard at its point";
    EXPECT_EQ(encodeNaming("decal.place", 3), NetEncodeResult::Ok) << "a mark still lands at its point";
}
