#include <gtest/gtest.h>

#include <app/Application.h>
#include <app/Engine.h>
#include <app/GameContexts.h>
#include <authored/VerbBinding.h>
#include <authored/VerbDispatcher.h>
#include <authored/VerbRegistry.h>
#include <authored/WorldVocabulary.h>
#include <net/NetCosmeticRelay.h>
#include <net/NetSession.h>
#include <net/UdpTransport.h>

#include <SDL3/SDL.h>

#include <cstddef>
#include <string>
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
        void FixedLogic(FixedLogicContext& ctx) { Owner->OnTick(ctx.Time.TickIndex); }
        void FrameUpdate(FrameUpdateContext&) { Owner->OnFrame(); }
    };

    void OnConfigure(GameConfigureContext& ctx) override
    {
        ctx.Config.Window.GraphicsApi = WindowGraphicsApi::None;
        ctx.Config.Debug.ConsoleLogging = false;
    }

    void OnRegisterVocabulary(World& world) override
    {
        VerbDefinition flash;
        flash.Name = "test.flash";
        flash.Scope = AuthoredScope::Cosmetic;
        flash.Prediction = AuthoredPrediction::Presentation;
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
    virtual void OnTick(std::uint64_t) {}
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

class HostingGame final : public RelayGame
{
public:
    using RelayGame::RelayGame;

    void Join() override
    {
        ASSERT_TRUE(Session->Host(0, SharedIdentity()));
        ASSERT_TRUE(Other.Connect(Session->LocalAddress(), SharedIdentity()));
    }

    // As content the authority runs alone does, once, after the other machine has joined.
    void OnTick(std::uint64_t tick) override
    {
        if (JoinedFrames == 0 || Ran)
            return;
        Ran = true;
        VerbDispatcher& verbs = *GetEngine().TryVerbs();
        CompiledVerbBinding binding;
        binding.Catalog = verbs.Registry().Catalog();
        binding.Verb = verbs.Registry().Find("test.flash");
        binding.Revision = verbs.Registry().Revision(binding.Verb);
        EXPECT_TRUE(verbs.Invoke(binding, {}, { .Tick = tick, .AuthorityAlone = true }).Accepted());
    }

    bool Ran = false;
};

class JoiningGame final : public RelayGame
{
public:
    JoiningGame(NetSession& host, std::vector<std::byte> payload)
        : RelayGame(host)
        , Payload(std::move(payload))
    {
    }

    void Join() override { ASSERT_TRUE(Session->Connect(Other.LocalAddress(), SharedIdentity())); }
    void OnJoined() override { Other.Broadcast(NetChannelKind::ReliableOrdered, Payload); }

    std::vector<std::byte> Payload;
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
        ASSERT_TRUE(game.Ran) << "the other machine never joined";
        EXPECT_EQ(game.Counter.Flashes, 1);
        ASSERT_EQ(game.Arrived.size(), 1u);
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
