#include <gtest/gtest.h>

#include <abilities/AbilityActivations.h>
#include <abilities/AbilityCueLog.h>
#include <abilities/AbilityDefinitionData.h>
#include <abilities/AbilityDefinitionResolve.h>
#include <abilities/AbilityGrantEntries.h>
#include <abilities/AbilityGrants.h>
#include <abilities/AbilityRegistry.h>
#include <abilities/AbilityRequestQueue.h>
#include <app/Application.h>
#include <app/Engine.h>
#include <app/GameContexts.h>
#include <core/json/JsonParser.h>
#include <ecs/World.h>
#include <ecs/WorldComponentSchema.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <net/NetReplicationComponents.h>
#include <net/NetSession.h>
#include <net/ReplicationRuntime.h>
#include <net/ReplicationSchemas.h>
#include <net/UdpTransport.h>
#include <world/ComponentRegistrar.h>
#include <world/RuntimeComponentSchema.h>
#include <world/RuntimeWorld.h>
#include <world/transform/TransformComponents.h>
#include <SDL3/SDL.h>

//=============================================================================
// Replication through the real frame
//
// The counterpart to NetSessionFrame.TheFramePhasesPumpTheSession. In each test
// the engine under test never has Publish or Apply called on it by anything
// here, so state can only cross if its own frame phases did the work. The other
// end of the wire is a bare session driven by hand.
//
// One engine per test: a process has one frame loop, and giving a test the
// ability to step a second engine's driver would be a seam that exists only for
// these two tests.
//=============================================================================

namespace
{
    NetIdentity TestIdentity()
    {
        NetIdentity identity;
        identity.ModuleFingerprint = 11;
        identity.WorldIdentity = 22;
        identity.FixedTickRateMilliHz = 60000;
        return identity;
    }

    // A replicated position is the nearest value the declared wire precision can
    // name, not the authority's float. Derived from the schema, so widening or
    // narrowing that precision moves this with it.
    constexpr float kWirePosition =
        2.0f * kNetPositionRange
        / static_cast<float>((std::uint32_t{ 1 } << kNetPositionBits) - 1u);

    Transform3f PoseAt(float x, float y, float z)
    {
        Transform3f pose;
        pose.Position = Vec3d{ x, y, z };
        return pose;
    }

    // A world of its own, built from the engine's schema so both ends agree on
    // component identity without sharing anything at runtime.
    struct StandaloneWorld
    {
        WorldComponentSchema Schema;
        ReplicationLayout Layout;
        World Entities;

        StandaloneWorld()
        {
            ComponentRegistrar components(&Schema, nullptr, &Layout);
            RegisterEngineComponents(components);
            Schema.Seal();
            Schema.Apply(Entities);
            Layout.Seal();
        }
    };

    //-------------------------------------------------------------------------
    // The engine hosts; a hand-driven client reads what its frame published.
    //-------------------------------------------------------------------------
    struct ClientPumpSystem
    {
        NetSession* Client = nullptr;
        StandaloneWorld* Mirror = nullptr;
        ReplicationRuntime* Replication = nullptr;
        Engine* Owner = nullptr;
        int Frames = 0;
        int Applied = 0;
        Vec3d SeenPosition;
        bool ExitsOnceTold = true;

        void FrameUpdate(FrameUpdateContext&)
        {
            ++Frames;
            const double now = Frames * (1.0 / 240.0);

            for (const NetSession::Delivery& delivery : Client->Pump(now))
            {
                const SnapshotApplyResult result = Replication->Apply(
                    delivery.Payload, Mirror->Entities, Mirror->Schema, Mirror->Layout);
                if (result.Ok() && result.EntitiesSpawned > 0)
                    ++Applied;
            }
            Client->Flush(now);

            for (const auto& [id, entity] : Replication->ClientEntities().All())
            {
                if (!Mirror->Entities.IsAlive(entity))
                    continue;
                if (const LocalTransform* t =
                        Mirror->Entities.TryGet<LocalTransform>(entity))
                    SeenPosition = t->Value.Position;
            }

            if ((Applied > 0 && ExitsOnceTold) || Frames > 3000)
                Owner->RequestExit();
        }
    };

    class HostingGame : public Game
    {
    public:
        HostingGame(NetSession& client, StandaloneWorld& mirror,
                    ReplicationRuntime& replication)
            : Client(client), Mirror(mirror), Replication(replication) {}

        void OnConfigure(GameConfigureContext& ctx) override
        {
            ctx.Config.Window.GraphicsApi = WindowGraphicsApi::None;
            ctx.Config.Debug.ConsoleLogging = false;
            ctx.Config.Runtime.TargetFps = 2000.0;
        }

        void OnStart(GameStartupContext&) override
        {
            NetSession* session = GetEngine().CreateNetSession(Transport);
            if (session == nullptr || !session->Host(0, TestIdentity()))
                return;
            Address = session->LocalAddress();

            World& world = GetEngine().World().Entities();
            Pawn = world.CreateEntity();
            world.AddComponent<NetReplicated>(Pawn);
            world.AddComponent<LocalTransform>(
                Pawn, LocalTransform{ PoseAt(12.0f, 34.0f, 56.0f) });
            Hosting = true;
        }

        void OnRegisterSystems(SystemRegisterContext& ctx) override
        {
            // Dialed here rather than in OnStart so the address is known and
            // the very first pumped frame already has the hello in flight.
            Dialed = Client.Connect(Address, TestIdentity());

            ClientPumpSystem& system = ctx.Schedule.Register<ClientPumpSystem>();
            system.Client = &Client;
            system.Mirror = &Mirror;
            system.Replication = &Replication;
            system.Owner = &GetEngine();
            Driver = &system;
        }

        void OnShutdown(GameShutdownContext&) override
        {
            // Copied out while the schedule still owns the system. Application
            // destroys the engine before Run returns, so a pointer into a
            // system is dangling by the time a test body could read it -- the
            // values happen to survive in freed memory, which is why this only
            // shows up under a sanitizer.
            if (Driver != nullptr)
            {
                Applied = Driver->Applied;
                SeenPosition = Driver->SeenPosition;
            }
        }

        UdpTransport Transport;
        NetSession& Client;
        StandaloneWorld& Mirror;
        ReplicationRuntime& Replication;
        NetAddress Address;
        EntityId Pawn;
        ClientPumpSystem* Driver = nullptr;
        bool Hosting = false;
        bool Dialed = false;
        int Applied = 0;
        Vec3d SeenPosition;
    };

    // Once the pawn has a name on the wire, someone gives a cue at it until the engine is asked to stop.
    struct CueAtThePawnSystem
    {
        Engine* Owner = nullptr;
        EntityId Pawn;
        EntityId Giver;
        AbilityId Ability;
        std::uint64_t CueNames = 0;
        std::uint64_t PawnsName = 0;

        void FrameUpdate(FrameUpdateContext&)
        {
            World& world = Owner->World().Entities();
            PawnsName = Owner->Replication().AuthorityEntities().TryFind(Pawn).Value;
            const AbilityCueLog* log = std::as_const(world).TryGet<AbilityCueLog>(Giver);
            if (PawnsName == 0 || log == nullptr)
                return;
            const ActiveAbilities& active = *std::as_const(world).TryGet<ActiveAbilities>(Giver);
            AbilityActivations& activations = world.GetResource<AbilityActivations>();
            if (activations.Record(active, 0).State == AbilityRecordState::Free)
            {
                world.GetResource<AbilityRequestQueue>().Push(
                    { .Kind = AbilityRequestKind::Activate, .Actor = Giver, .Ability = Ability });
                return;
            }
            AbilityRecordLocals& near = activations.Locals(active, 0);
            near.Values[0].Set = true;
            near.EntityCount = 1;
            near.Entities[0] = Pawn;
            if (const std::uint16_t newest = NewestAbilityCue(*log); newest != 0)
            {
                CueNames = log->Entries[newest % kAbilityCueLogCapacity].TargetName;
                Owner->RequestExit();
            }
        }
    };

    class HostingGameThatGivesCues final : public HostingGame
    {
    public:
        using HostingGame::HostingGame;

        void OnRegisterSystems(SystemRegisterContext& ctx) override
        {
            HostingGame::OnRegisterSystems(ctx);
            Driver->ExitsOnceTold = false;
            World& world = GetEngine().World().Entities();
            constexpr std::string_view kPath = "asset://abilities/at_each.sdata";
            AbilityDeclaration declaration;
            std::vector<AssetRef> dependencies;
            std::vector<AbilityDiagnostic> diagnostics;
            (void)world.GetResource<GameplayTagRegistry>().RegisterTag("cue.spark");
            EXPECT_TRUE(CompileAbilityDeclaration(*JsonParse(R"({
                "locals": [ { "key": "l_near", "type": "entities" } ],
                "phases": [ { "key": "p_go", "while": { "every": 1, "ops": [
                                { "key": "o_spark", "op": "cue", "cue": "cue.spark", "targets": "l_near" } ] },
                              "then": [ { "key": "t_end", "on": "timeout", "ticks": 100000, "to": "end" } ] } ] })"),
                                                  declaration, dependencies, diagnostics));
            AbilityDefinition definition;
            EXPECT_TRUE(ResolveAbilityDeclaration(declaration, kPath, MakeAbilityResolveEnvironment(world), definition,
                                                  diagnostics));
            CueAtThePawnSystem& system = ctx.Schedule.Register<CueAtThePawnSystem>();
            system.Owner = &GetEngine();
            system.Pawn = Pawn;
            system.Ability = world.GetResource<AbilityRegistry>().Define(kPath, std::move(definition));
            system.Giver = world.CreateEntity();
            world.AddComponent<LocalTransform>(system.Giver, LocalTransform{});
            world.AddComponent<AbilityGrants>(system.Giver, AbilityGrants{});
            const std::uint16_t entry =
                world.GetResource<AbilityGrantEntries>().Intern({ "g", system.Ability, {} });
            (void)GrantAbility(world, system.Giver, system.Ability, AbilityGrantKind::Authored, entry);
            Cues = &system;
        }

        void OnShutdown(GameShutdownContext& ctx) override
        {
            HostingGame::OnShutdown(ctx);
            CueNames = Cues->CueNames;
            PawnsName = Cues->PawnsName;
        }

        CueAtThePawnSystem* Cues = nullptr;
        std::uint64_t CueNames = 0;
        std::uint64_t PawnsName = 0;
    };

    //-------------------------------------------------------------------------
    // The engine joins; a hand-driven authority publishes into its frame.
    //-------------------------------------------------------------------------
    struct AuthorityPumpSystem
    {
        NetSession* Authority = nullptr;
        StandaloneWorld* Source = nullptr;
        ReplicationRuntime* Replication = nullptr;
        Engine* Owner = nullptr;
        int Frames = 0;

        void FrameUpdate(FrameUpdateContext&)
        {
            ++Frames;
            const double now = Frames * (1.0 / 240.0);

            (void)Authority->Pump(now);
            (void)Replication->Publish(*Authority, Source->Entities, Source->Layout,
                                       static_cast<std::uint64_t>(Frames));
            Authority->Flush(now);

            const bool mirrored =
                Owner->Replication().ClientEntities().Size() > 0;
            if (mirrored || Frames > 3000)
                Owner->RequestExit();
        }
    };

    class JoiningGame final : public Game
    {
    public:
        JoiningGame(NetSession& authority, StandaloneWorld& source,
                    ReplicationRuntime& replication, const NetAddress& address)
            : Authority(authority), Source(source), Replication(replication),
              Address(address) {}

        void OnConfigure(GameConfigureContext& ctx) override
        {
            ctx.Config.Window.GraphicsApi = WindowGraphicsApi::None;
            ctx.Config.Debug.ConsoleLogging = false;
            ctx.Config.Runtime.TargetFps = 2000.0;
        }

        void OnStart(GameStartupContext&) override
        {
            NetSession* session = GetEngine().CreateNetSession(Transport);
            if (session == nullptr)
                return;
            Joined = session->Connect(Address, TestIdentity());
        }

        void OnRegisterSystems(SystemRegisterContext& ctx) override
        {
            AuthorityPumpSystem& system = ctx.Schedule.Register<AuthorityPumpSystem>();
            system.Authority = &Authority;
            system.Source = &Source;
            system.Replication = &Replication;
            system.Owner = &GetEngine();
        }

        void OnShutdown(GameShutdownContext&) override
        {
            // Read while the world is still alive.
            World& world = GetEngine().World().Entities();
            Mirrored = static_cast<int>(
                GetEngine().Replication().ClientEntities().Size());
            for (const auto& [id, entity] :
                 GetEngine().Replication().ClientEntities().All())
            {
                if (!world.IsAlive(entity))
                    continue;
                if (const LocalTransform* t = world.TryGet<LocalTransform>(entity))
                    SeenPosition = t->Value.Position;
            }
        }

        UdpTransport Transport;
        NetSession& Authority;
        StandaloneWorld& Source;
        ReplicationRuntime& Replication;
        NetAddress Address;
        bool Joined = false;
        int Mirrored = 0;
        Vec3d SeenPosition;
    };
}

// Nothing here calls Publish on the engine, so a snapshot can only reach the
// hand-driven client if the engine's own FlushNet phase produced one.
TEST(ReplicationFrame, TheFlushPhasePublishesWhatTheAuthorityHolds)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");

    UdpTransport clientTransport;
    NetSession client(clientTransport);
    StandaloneWorld mirror;
    ReplicationRuntime replication;

    Application app(0, nullptr);
    HostingGame game(client, mirror, replication);
    ASSERT_EQ(app.Run(game), 0);

    ASSERT_TRUE(game.Hosting) << "the engine never started hosting";
    ASSERT_TRUE(game.Dialed) << "the hand-driven client never opened a socket";
    ASSERT_NE(game.Driver, nullptr) << "the pump system was never registered";

    EXPECT_GT(game.Applied, 0)
        << "the flush phase never published a snapshot";
    EXPECT_NEAR(game.SeenPosition.X, 12.0f, kWirePosition);
    EXPECT_NEAR(game.SeenPosition.Y, 34.0f, kWirePosition);
    EXPECT_NEAR(game.SeenPosition.Z, 56.0f, kWirePosition);
}

// The abilities of an engine are told what the wire calls their targets, or an owner would be shown their guesses twice.
TEST(ReplicationFrame, ACueAtATargetCarriesTheNameTheWireKnowsItBy)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    UdpTransport clientTransport;
    NetSession client(clientTransport);
    StandaloneWorld mirror;
    ReplicationRuntime replication;
    Application app(0, nullptr);
    HostingGameThatGivesCues game(client, mirror, replication);
    ASSERT_EQ(app.Run(game), 0);
    ASSERT_NE(game.PawnsName, 0u);
    EXPECT_EQ(game.CueNames, game.PawnsName);
}

// The mirror image: nothing here calls Apply on the engine, so the entity can
// only appear in its world if its own PumpNet phase applied the snapshot.
TEST(ReplicationFrame, ThePumpPhaseAppliesWhatTheAuthoritySends)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");

    UdpTransport authorityTransport;
    NetSession authority(authorityTransport);
    ASSERT_TRUE(authority.Host(0, TestIdentity()));

    StandaloneWorld source;
    const EntityId pawn = source.Entities.CreateEntity();
    source.Entities.AddComponent<NetReplicated>(pawn);
    source.Entities.AddComponent<LocalTransform>(
        pawn, LocalTransform{ PoseAt(-7.5f, 2.25f, 100.0f) });

    ReplicationRuntime replication;

    Application app(0, nullptr);
    JoiningGame game(authority, source, replication, authority.LocalAddress());
    ASSERT_EQ(app.Run(game), 0);

    ASSERT_TRUE(game.Joined) << "the engine never dialed the authority";
    EXPECT_EQ(game.Mirrored, 1) << "the pump phase never applied a snapshot";
    EXPECT_NEAR(game.SeenPosition.X, -7.5f, kWirePosition);
    EXPECT_NEAR(game.SeenPosition.Y, 2.25f, kWirePosition);
    EXPECT_NEAR(game.SeenPosition.Z, 100.0f, kWirePosition);
}
