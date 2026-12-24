#include <gtest/gtest.h>

#include <app/Engine.h>
#include <app/EngineSchedule.h>
#include <app/Game.h>
#include <app/GameContexts.h>
#include <attributes/AttributeRegistry.h>
#include <attributes/AttributeSet.h>
#include <authored/AuthoredEventDispatcher.h>
#include <ecs/World.h>
#include <effects/EffectRegistry.h>
#include <effects/EffectSystem.h>
#include <logic/AttributeCrossed.h>

#include <SDL3/SDL.h>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

// The settle runs in the engine's own tick: a hit in one tick's fixed logic is
// heard at the next tick's drain, once.

namespace
{
class EmptyRoot
{
public:
    EmptyRoot()
        : Path(std::filesystem::temp_directory_path() / "sencha-attribute-crossed-frame-root")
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

struct StrikeOnce
{
    Engine* Host = nullptr;
    EntityId Target;
    EffectId Hit;
    std::optional<std::uint64_t>* StruckAt = nullptr;
    int Frames = 0;

    void FixedLogic(FixedLogicContext& ctx)
    {
        if (!StruckAt->has_value() && Hit.IsValid())
        {
            (void)ApplyEffect(ctx.Entities, Target, Hit, ctx.Time);
            *StruckAt = ctx.Time.TickIndex;
        }
    }

    void FrameUpdate(FrameUpdateContext&)
    {
        if (++Frames >= 400)
            Host->RequestExit();
    }
};

class StrikeGame final : public Game
{
public:
    explicit StrikeGame(std::string root)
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

    void OnStart(GameStartupContext&) override
    {
        World& world = GetEngine().World().Entities();
        AttributeRegistry& attributes = world.GetResource<AttributeRegistry>();
        const AttributeId health = attributes.RegisterAttribute("Health", 0.0f, 100.0f, 100.0f);
        const float zero[] = { 0.0f };
        (void)attributes.SetThresholds(health, zero);
        EffectDefinition lethal{};
        lethal.Modifiers = { { health, ModifierOp::Add, -150.0f } };
        Hit = world.GetResource<EffectRegistry>().Register("lethal", lethal);
        Target = world.CreateEntity();
        AttributeSet set;
        set.Add(health, 100.0f);
        world.AddComponent<AttributeSet>(Target, set);
        if (AuthoredEventDispatcher* events = GetEngine().TryAuthoredEvents())
            Heard = events->Subscribe<&StrikeGame::Deliver>(events->Registry().Resolve(kAuthoredEventName<AttributeCrossed>),
                                                            EntityId{}, *this);
    }

    void OnRegisterSystems(SystemRegisterContext& ctx) override
    {
        StrikeOnce& strikes = ctx.Schedule.Register<StrikeOnce>();
        strikes.Host = &GetEngine();
        strikes.Target = Target;
        strikes.Hit = Hit;
        strikes.StruckAt = &StruckAt;
    }

    void OnShutdown(GameShutdownContext&) override { Heard.Reset(); }

    static void Deliver(StrikeGame& self, const AuthoredEventDelivery& delivery)
    {
        const std::optional<AttributeCrossed> crossed = ReadAttributeCrossed(delivery);
        if (crossed)
            self.Delivered.push_back({ *crossed, delivery.Source, delivery.Tick });
    }

    struct Delivery
    {
        AttributeCrossed Crossed;
        EntityId Source;
        std::uint64_t Tick = 0;
    };

    std::string Root;
    EntityId Target;
    EffectId Hit;
    std::optional<std::uint64_t> StruckAt;
    std::vector<Delivery> Delivered;
    AuthoredEventSubscription Heard;
};
} // namespace

TEST(AttributeCrossedFrame, AHitInFixedLogicIsHeardOnceAtTheNextTicksDrain)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    const EmptyRoot root;
    StrikeGame game(root.String());

    EngineConfig config;
    GameConfigureContext configure{ .Config = config };
    game.OnConfigure(configure);

    Engine engine(config);
    ASSERT_EQ(engine.Run(game), 0);
    engine.Shutdown();

    ASSERT_TRUE(game.StruckAt.has_value()) << "the strike never ran";
    ASSERT_EQ(game.Delivered.size(), 1u);
    const StrikeGame::Delivery& heard = game.Delivered.front();
    EXPECT_EQ(heard.Tick, *game.StruckAt + 1);
    EXPECT_EQ(heard.Source, game.Target);
    EXPECT_EQ(heard.Crossed.Attribute, "Health");
    EXPECT_FLOAT_EQ(heard.Crossed.Threshold, 0.0f);
    EXPECT_FLOAT_EQ(heard.Crossed.Before, 100.0f);
    EXPECT_FLOAT_EQ(heard.Crossed.After, 0.0f);
    EXPECT_EQ(heard.Crossed.Direction, ThresholdDirection::Fell);
}
