#include <gtest/gtest.h>

#include <app/Engine.h>
#include <app/EngineSchedule.h>
#include <app/Game.h>
#include <app/GameContexts.h>
#include <authored/AuthoredApi.h>
#include <authored/VerbBinding.h>
#include <authored/VerbDispatcher.h>
#include <authored/WorldVocabulary.h>
#include <ecs/World.h>
#include <time/ActorTime.h>
#include <time/ActorTimeVerbs.h>
#include <world/EntityDestruction.h>
#include <world/SimulationAuthority.h>
#include <world/transform/TransformComponents.h>

#include <SDL3/SDL.h>

#include <array>
#include <filesystem>
#include <string>
#include <vector>

namespace
{
struct Family
{
    EntityId Root;
    EntityId Child;
    EntityId Grandchild;
    EntityId Stranger;
};

Family MakeFamily(World& world)
{
    if (!world.IsRegistered<Parent>())
        world.RegisterComponent<Parent>();
    Family family;
    family.Root = world.CreateEntity();
    family.Child = world.CreateEntity();
    family.Grandchild = world.CreateEntity();
    family.Stranger = world.CreateEntity();
    world.AddComponent<Parent>(family.Child, Parent{ .Entity = family.Root });
    world.AddComponent<Parent>(family.Grandchild, Parent{ .Entity = family.Child });
    return family;
}
} // namespace

TEST(EntityDestruction, AnEntityEndsWithEverythingParentedUnderItOnlyWhenThePassEnds)
{
    World world;
    const Family family = MakeFamily(world);

    ASSERT_TRUE(RequestEntityDestroy(world, family.Root));
    EXPECT_TRUE(world.IsAlive(family.Root)) << "torn out from under the caller that asked";

    DestroyRequestedEntities(world);
    EXPECT_FALSE(world.IsAlive(family.Root));
    EXPECT_FALSE(world.IsAlive(family.Child));
    EXPECT_FALSE(world.IsAlive(family.Grandchild)) << "a descendant two levels down outlived its root";
    EXPECT_TRUE(world.IsAlive(family.Stranger));
}

TEST(EntityDestruction, AskingTwiceOrForAChildAlreadyCoveredEndsEachOnce)
{
    World world;
    const Family family = MakeFamily(world);

    EXPECT_TRUE(RequestEntityDestroy(world, family.Child));
    EXPECT_TRUE(RequestEntityDestroy(world, family.Root));
    EXPECT_TRUE(RequestEntityDestroy(world, family.Root));
    DestroyRequestedEntities(world);

    EXPECT_FALSE(world.IsAlive(family.Child));
    EXPECT_FALSE(world.IsAlive(family.Grandchild));
    EXPECT_TRUE(world.GetResource<PendingEntityDestroys>().Entities.empty());
}

TEST(EntityDestruction, OnlyTheAuthorityEndsAnEntity)
{
    World world;
    const Family family = MakeFamily(world);
    world.SetResource(SimulationAuthority{ .Authoritative = false });

    EXPECT_FALSE(RequestEntityDestroy(world, family.Root));
    DestroyRequestedEntities(world);
    EXPECT_TRUE(world.IsAlive(family.Root)) << "a client ended what only the authority may";
}

TEST(EntityDestruction, AnEntityAlreadyGoneIsRefused)
{
    World world;
    const Family family = MakeFamily(world);
    world.DestroyEntity(family.Stranger);

    EXPECT_FALSE(RequestEntityDestroy(world, family.Stranger));
    EntityDestroyOperations verb(world);
    EXPECT_EQ(verb.Destroy(family.Stranger), VerbAdmission::Refused);
    EXPECT_EQ(verb.Destroy(family.Root), VerbAdmission::Accepted);
}

TEST(EntityDestruction, AnEntityEndedDuringThePassIsGoneBeforeTheNextOne)
{
    World world;
    const Family family = MakeFamily(world);
    ASSERT_TRUE(RequestEntityDestroy(world, family.Root));
    world.DestroyEntity(family.Root);
    world.DestroyEntity(family.Child);
    world.DestroyEntity(family.Grandchild);

    DestroyRequestedEntities(world);
    EXPECT_TRUE(world.IsAlive(family.Stranger)) << "a stale request reached a recycled slot";
}

namespace
{
class EmptyRoot
{
public:
    EmptyRoot()
        : Path(std::filesystem::temp_directory_path() / "sencha-entity-destruction-root")
    {
        std::filesystem::remove_all(Path);
        std::filesystem::create_directories(Path);
    }
    ~EmptyRoot()
    {
        std::error_code ec;
        std::filesystem::remove_all(Path, ec);
    }
    [[nodiscard]] std::string String() const { return Path.string(); }

private:
    std::filesystem::path Path;
};

struct Observations
{
    bool AliveLaterInThePass = false;
    bool AliveInPostFixed = true;
    bool ChildAliveInPostFixed = true;
    bool Asked = false;
    bool TookItsHold = false;
    bool TickedOnceItWasGone = false;
    std::size_t HoldsOnceItWasGone = 0;
};

bool HoldTimeOf(Engine& engine, World& world, EntityId holder, EntityId actor)
{
    world.AddComponent<ActorTime>(actor);
    VerbBindingArgument target;
    target.Key = "target";
    target.Source = VerbArgumentSource::Input;
    target.Text = "target";
    VerbBindingArgument scale;
    scale.Key = "scale";
    scale.Literal = JsonValue(0.5);
    VerbBindingDesc slow;
    slow.Key = "slow";
    slow.KeyId = MakeVerbBindingKey(slow.Key);
    slow.VerbName = std::string(AuthoredApiDefinition<ActorTimeOperations>::Name_Scale);
    slow.Inputs = { "target" };
    slow.Arguments = { target, scale };
    CompiledVerbBinding binding;
    std::vector<std::string> errors;
    if (!CompileVerbBinding(slow, MakeVerbBindingEnvironment(world), binding, errors))
        return false;
    const std::array inputs{ AuthoredValue::Entity(actor) };
    return engine.TryVerbs()->AcquireLease(binding, inputs, LeaseOwner{ .Entity = holder, .Key = 1 }).Accepted();
}

struct AskingSystem
{
    Engine* Host = nullptr;
    Family* Target = nullptr;
    Observations* Seen = nullptr;

    void FixedLogic(FixedLogicContext& ctx)
    {
        if (Seen->Asked)
            return;
        *Target = MakeFamily(ctx.Entities);
        Seen->TookItsHold = HoldTimeOf(*Host, ctx.Entities, Target->Root, Target->Stranger);
        Seen->Asked = RequestEntityDestroy(ctx.Entities, Target->Root);
    }
};

struct WatchingSystem
{
    static constexpr int kMostFrames = 1000;
    Engine* Host = nullptr;
    Family* Target = nullptr;
    Observations* Seen = nullptr;
    int Frames = 0;

    static void Order(SystemOrder& order) { order.After<AskingSystem>(); }

    void FixedLogic(FixedLogicContext& ctx)
    {
        if (Seen->Asked && Target->Root.IsValid() && ctx.Entities.IsAlive(Target->Root))
            Seen->AliveLaterInThePass = true;
        if (Seen->Asked && !ctx.Entities.IsAlive(Target->Root))
        {
            Seen->TickedOnceItWasGone = true;
            Seen->HoldsOnceItWasGone = Host->TryVerbs()->LeasesHeld();
        }
    }

    void PostFixed(PostFixedContext& ctx)
    {
        if (!Seen->Asked)
            return;
        Seen->AliveInPostFixed = ctx.Entities.IsAlive(Target->Root);
        Seen->ChildAliveInPostFixed = ctx.Entities.IsAlive(Target->Child);
    }

    void FrameUpdate(FrameUpdateContext&)
    {
        if (Seen->TickedOnceItWasGone || ++Frames >= kMostFrames)
            Host->RequestExit();
    }
};

class DestroyingGame final : public Game
{
public:
    explicit DestroyingGame(std::string root)
        : Root(std::move(root))
    {
    }

    void OnConfigure(GameConfigureContext& ctx) override
    {
        ctx.Config.Window.GraphicsApi = WindowGraphicsApi::None;
        ctx.Config.Debug.ConsoleLogging = false;
        ctx.Config.Runtime.TargetFps = 1000.0;
        ctx.Config.Runtime.ContentRoots = { Root };
    }

    void OnRegisterSystems(SystemRegisterContext& ctx) override
    {
        AskingSystem& asking = ctx.Schedule.Register<AskingSystem>();
        asking.Host = &GetEngine();
        asking.Target = &Target;
        asking.Seen = &Seen;
        WatchingSystem& watching = ctx.Schedule.Register<WatchingSystem>();
        watching.Host = &GetEngine();
        watching.Target = &Target;
        watching.Seen = &Seen;
    }

    std::string Root;
    Family Target;
    Observations Seen;
};
} // namespace

TEST(EntityDestruction, TheFrameEndsWhatTheLogicPassAskedForBeforeTheTickMovesOn)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    const EmptyRoot root;
    DestroyingGame game(root.String());

    EngineConfig config;
    GameConfigureContext configure{ .Config = config };
    game.OnConfigure(configure);

    Engine engine(config);
    ASSERT_EQ(engine.Run(game), 0);
    engine.Shutdown();

    ASSERT_TRUE(game.Seen.Asked) << "no fixed tick ran";
    EXPECT_TRUE(game.Seen.AliveLaterInThePass) << "a later system in the same pass lost the entity";
    EXPECT_FALSE(game.Seen.AliveInPostFixed) << "the end of the pass did not end it";
    EXPECT_FALSE(game.Seen.ChildAliveInPostFixed);
    ASSERT_TRUE(game.Seen.TookItsHold);
    ASSERT_TRUE(game.Seen.TickedOnceItWasGone);
    EXPECT_EQ(game.Seen.HoldsOnceItWasGone, 0u) << "the next tick began with a hold nobody has";
}
