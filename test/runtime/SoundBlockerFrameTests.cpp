#include <gtest/gtest.h>

#include <app/Application.h>
#include <app/Engine.h>
#include <app/EngineSchedule.h>
#include <app/Game.h>
#include <app/GameContexts.h>
#include <ecs/World.h>
#include <physics/PhysicsRegistration.h>
#include <physics/components/Collider.h>
#include <physics/components/RigidBody.h>
#include <spatial/acoustic/SoundBlocker.h>
#include <spatial/acoustic/ZoneAcoustics.h>
#include <world/RuntimeWorld.h>
#include <world/transform/TransformComponents.h>

#include <SDL3/SDL.h>

#include <optional>

// A door in a host without a window: the authored components are all it takes, and the doorway opens as it moves.

namespace
{
constexpr ZoneId kHouse{ 7 };

AcousticZone OneDoorway()
{
    AcousticZone zone;
    zone.Cells.Lattice = { .Zone = Aabb3d({ -8.0f, -8.0f, -8.0f }, { 8.0f, 8.0f, 8.0f }), .Step = 1.0f, .Levels = 4 };
    zone.Cells.Cells = { AcousticCell(AcousticCellKind::Clear, 0) };
    zone.Nodes.resize(2);
    AcousticOpening& opening = zone.Openings.emplace_back();
    opening.NodeA = 0;
    opening.NodeB = 1;
    opening.Frame.HalfExtents = Vec2d(0.5f, 1.0f);
    opening.Area = 2.0f;
    opening.Depth = 0.2f;
    return zone;
}

struct Heard
{
    std::optional<float> WhileShut;
    std::optional<float> OnceAside;
};

struct SlideAside
{
    static constexpr int kSettled = 10;

    Engine* Host = nullptr;
    EntityId Door;
    Heard* Results = nullptr;
    int Ticks = 0;

    [[nodiscard]] static float LossOf(const World& world)
    {
        return world.GetResource<AcousticZones>().Find(kHouse)->Ways.front().BlockedLoss.Decibels;
    }

    void FixedLogic(FixedLogicContext& context)
    {
        ++Ticks;
        if (Ticks == kSettled)
        {
            Results->WhileShut = LossOf(context.Entities);
            context.Entities.TryGet<LocalTransform>(Door)->Value.Position = Vec3d(3.0f, 0.0f, 0.0f);
        }
        if (Ticks == kSettled * 2)
        {
            Results->OnceAside = LossOf(context.Entities);
            Host->RequestExit();
        }
    }
};

class DoorGame final : public Game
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
        World& world = GetEngine().World().Entities();
        world.AddResource<AcousticZones>().Put(
            kHouse, { .Zone = OneDoorway(), .SurfaceTags = {}, .Ways = {}, .Joins = {} }, {});
        Door = world.CreateEntity();
        world.AddComponent<LocalTransform>(Door, {});
        world.AddComponent<WorldTransform>(Door, {});
        world.AddComponent<Collider>(Door, { .Shape = CollisionShape::MakeBox(Vec3d(0.5f, 1.0f, 0.05f)) });
        world.AddComponent<RigidBody>(Door, { .Motion = BodyMotion::Kinematic });
        world.AddComponent<SoundBlocker>(Door, { .Decibels = 30.0f });
    }

    void OnRegisterSystems(SystemRegisterContext& ctx) override
    {
        RegisterPhysics(ctx.Schedule);
        SlideAside& slide = ctx.Schedule.Register<SlideAside>();
        slide.Host = &GetEngine();
        slide.Door = Door;
        slide.Results = &Results;
    }

    EntityId Door;
    Heard Results;
};
} // namespace

TEST(SoundBlockerFrames, ADoorwayOpensToSoundAsItsDoorSlidesAside)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    Application app(0, nullptr);
    DoorGame game;
    ASSERT_EQ(app.Run(game), 0);
    ASSERT_TRUE(game.Results.WhileShut.has_value());
    EXPECT_NEAR(*game.Results.WhileShut, 30.0f, 0.01f);
    ASSERT_TRUE(game.Results.OnceAside.has_value());
    EXPECT_EQ(*game.Results.OnceAside, 0.0f);
}
