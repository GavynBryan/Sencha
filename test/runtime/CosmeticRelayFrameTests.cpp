#include <gtest/gtest.h>

#include <app/Application.h>
#include <app/Engine.h>
#include <app/EngineVocabulary.h>
#include <app/GameContexts.h>
#include <authored/AuthoredValue.h>
#include <authored/VerbBinding.h>
#include <authored/VerbDispatcher.h>
#include <authored/VerbRegistry.h>
#include <authored/WorldVocabulary.h>
#include <ecs/World.h>
#include <net/NetChannel.h>
#include <net/NetCosmeticRelay.h>
#include <net/NetCosmeticVerb.h>
#include <net/NetReplicationComponents.h>
#include <net/NetSession.h>
#include <net/UdpTransport.h>
#include <world/transform/TransformComponents.h>

#include <SDL3/SDL.h>

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The frame's half of the relay: a hosting engine sends what its content started, and a client engine runs what
// arrives. The other machine is a bare session the test owns.

namespace
{
constexpr int kLingerFrames = 120;

NetIdentity SharedIdentity()
{
    return NetIdentity{ .ModuleFingerprint = 7, .WorldIdentity = 9, .FixedTickRateMilliHz = 60000 };
}

bool IsCosmetic(const std::vector<std::byte>& payload)
{
    return !payload.empty() && static_cast<NetPayloadKind>(payload[0]) == NetPayloadKind::CosmeticVerb;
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
            if (IsCosmetic(delivery.Payload))
                Arrived.push_back(std::move(delivery.Payload));
        Other.Flush(now);
        const NetSession& client = Session->Role() == NetSessionRole::Client ? *Session : Other;
        if (client.IsConnected() && JoinedFrames++ == 0)
            OnJoined();
        if (JoinedFrames > kLingerFrames || Frames > 2000)
            GetEngine().RequestExit();
    }

    NetSession& Other;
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
        CompiledVerbBinding binding;
        binding.Catalog = verbs.Registry().Catalog();
        binding.Verb = verbs.Registry().Find(verb);
        binding.Revision = verbs.Registry().Revision(binding.Verb);
        binding.Constants = std::move(arguments);
        EXPECT_TRUE(verbs.Invoke(binding, {}, { .Tick = tick, .RelayToPeers = true }).Accepted());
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
        AuthoredArguments play(4);
        play.Set(0, AuthoredValue::DataAsset({ .Type = AssetType::Data, .Path = "asset://clang.sdata" }));
        play.Set(1, AuthoredValue::Entity(world.CreateEntity()));
        play.Set(2, AuthoredValue::Vector({ { 1.0, 2.0, 3.0 }, 3 }));
        play.Set(3, AuthoredValue::Float(1.0));
        Run("audio.play", std::move(play), tick);
    }

    bool Played = false;
    std::uint64_t Lost = 0;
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
        return NetEncodeCosmeticVerb(definition, arguments, { .WillBeNamed = [](EntityId) { return false; } }, writer);
    };
    EXPECT_EQ(encodeNaming("camera.shake", 2), NetEncodeResult::Unsendable);
    EXPECT_EQ(encodeNaming("camera.fov_scale", 4), NetEncodeResult::Unsendable);
    EXPECT_EQ(encodeNaming("audio.play", 1), NetEncodeResult::Ok) << "a sound is still heard at its point";
    EXPECT_EQ(encodeNaming("decal.place", 3), NetEncodeResult::Ok) << "a mark still lands at its point";
}
