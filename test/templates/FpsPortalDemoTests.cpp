#include <app/Engine.h>
#include <app/EngineSchedule.h>
#include <app/Game.h>
#include <app/GameContexts.h>
#include <app/GameModuleLoader.h>
#include <controller/LookOrientation.h>
#include <core/config/EngineConfig.h>
#include <core/console/ConsoleStartupScript.h>
#include <ecs/World.h>
#include <input/InputControl.h>
#include <input/InputFrame.h>
#include <movement/LinkTraversal.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/LinkCrossing.h>
#include <participant/LocalControl.h>
#include <physics/CharacterMoverPool.h>
#include <physics/PhysicsStepSystem.h>
#include <world/transform/TransformComponents.h>

#include <SDL3/SDL.h>
#include <gtest/gtest.h>

#include <format>
#include <optional>
#include <string>
#include <vector>

//=============================================================================
// The fps pawn walking into each aperture of the portal demo world
// (docs/renderer/linked-views.md, "Demo") through the template's real module
// and input path, from across the whole width it fits, not only its centre line.
//=============================================================================
#if !defined(TEST_FPS_MODULE_PATH)
TEST(FpsPortalDemo, RequiresTheFpsModule)
{
    GTEST_SKIP() << "fps is not in SENCHA_BUILD_TEMPLATES";
}
#else
namespace
{
    constexpr double kFramesPerSecond = 240.0;
    constexpr int kSettleFrames = 30;
    // Two metres at a walk takes well under a second; a pawn still short after this is stuck.
    constexpr int kWalkFrames = 480;
    // Then on out of the exit for half a second, which takes even a jumping pawn clear of it.
    constexpr int kLeaveFrames = 120;

    // Keys W/S/A/D and the left stick, as a player holds them.
    struct Hands
    {
        bool Forward = false;
        bool Back = false;
        bool Left = false;
        bool Right = false;
        float StickX = 0.0f;
        float StickY = 0.0f;
        bool Jump = false;
    };

    struct Approach
    {
        std::string Name;
        Vec3d Start = Vec3d::Zero();
        Hands Input{};
        // The walk frames during which jump is held, if any.
        int JumpFrom = -1;
        int JumpTo = -1;
        // Frames the input stays held after crossing, then the frames it rests
        // before walking back with Return, when there is one.
        int LeaveFrames = kLeaveFrames;
        int RestFrames = 0;
        std::optional<Hands> Return{};
    };

    struct Outcome
    {
        std::string Name;
        bool Crossed = false;
        Vec3d Arrival = Vec3d::Zero();
        Vec3d End = Vec3d::Zero();
        CrossingPhase Phase = CrossingPhase::Clear;
        std::uint64_t RecessReports = 0;
        bool CameBack = false;
    };

    void Press(InputFrame& input, const Hands& hands)
    {
        static const InputControl w = *ParseInputControl("key.w");
        static const InputControl s = *ParseInputControl("key.s");
        static const InputControl a = *ParseInputControl("key.a");
        static const InputControl d = *ParseInputControl("key.d");
        static const InputControl space = *ParseInputControl("key.space");
        input.SetButton(w, hands.Forward);
        input.SetButton(s, hands.Back);
        input.SetButton(a, hands.Left);
        input.SetButton(d, hands.Right);
        input.SetButton(space, hands.Jump);
        input.GamepadConnected = true;
        // Stick up reads negative; the profile inverts it into forward.
        input.GamepadAxes[static_cast<std::size_t>(GamepadAxis::LeftX)] = hands.StickX;
        input.GamepadAxes[static_cast<std::size_t>(GamepadAxis::LeftY)] = -hands.StickY;
    }

    // Places the pawn facing north at each approach's start, lets it settle, then
    // holds the approach's input until it crosses and on out of the exit.
    struct ApproachProbe
    {
        enum class Stage : std::uint8_t
        {
            Booting,
            Placing,
            Settling,
            Walking,
            Leaving,
            Resting,
            Returning,
            Finished,
        };

        Engine* Host = nullptr;
        std::vector<Approach> Approaches;
        std::vector<Outcome> Outcomes;
        Stage At = Stage::Booting;
        std::size_t Current = 0;
        int InStage = 0;
        int Frames = 0;
        EntityId Pawn;
        std::uint64_t CommitsBefore = 0;
        Vec3d Arrival = Vec3d::Zero();

        void Enter(Stage stage)
        {
            At = stage;
            InStage = 0;
        }

        void FixedLogic(FixedLogicContext& ctx)
        {
            if (At != Stage::Placing)
                return;
            CharacterMoverPool& movers = Host->Schedule().Get<PhysicsStepSystem>()->GetCharacterMovers();
            PlaceCharacterCentre(ctx.Entities, &movers, Pawn, Approaches[Current].Start, CharacterPlacement::Snapped);
            if (LookOrientation* look = ctx.Entities.TryGet<LookOrientation>(Pawn))
                look->Yaw = look->Pitch = 0.0f;
            if (KinematicState* motion = ctx.Entities.TryGet<KinematicState>(Pawn))
                motion->Velocity = Vec3d::Zero();
            Enter(Stage::Settling);
        }

        void FrameUpdate(FrameUpdateContext& ctx)
        {
            World& world = ctx.Entities;
            Press(ctx.Input, Hands{});
            if (++Frames > 60000 || At == Stage::Finished)
            {
                if (At != Stage::Finished)
                    Enter(Stage::Finished);
                Host->RequestExit();
                return;
            }
            const EntityId pawn = LocalControlSubjectOf(world);
            if (!pawn.IsValid() || !world.IsAlive(pawn) || !world.HasComponent<KinematicState>(pawn))
                return;
            Pawn = pawn;
            ++InStage;
            const LinkCrossings* log = world.TryGetResource<LinkCrossings>();
            const std::uint64_t commits = log != nullptr ? log->Stats.Commits : 0;
            switch (At)
            {
            case Stage::Booting:
                if (InStage >= 120)
                    Enter(Stage::Placing);
                return;
            case Stage::Placing: return;
            case Stage::Settling:
                if (InStage >= kSettleFrames)
                {
                    CommitsBefore = commits;
                    Enter(Stage::Walking);
                }
                return;
            case Stage::Walking:
            case Stage::Leaving:
            case Stage::Resting:
            case Stage::Returning: break;
            case Stage::Finished: return;
            }
            const Vec3d centre = world.TryGet<LocalTransform>(pawn)->Value.Position;
            const bool crossed = commits > CommitsBefore;
            if (At == Stage::Walking && crossed)
            {
                Arrival = centre;
                Enter(Stage::Leaving);
            }
            const Approach& approach = Approaches[Current];
            if (At == Stage::Leaving && InStage >= approach.LeaveFrames && approach.Return)
                Enter(Stage::Resting);
            if (At == Stage::Resting && InStage >= approach.RestFrames)
                Enter(Stage::Returning);
            const bool cameBack = commits > CommitsBefore + 1;
            if (At == Stage::Resting)
                return;
            if (At == Stage::Returning && !cameBack && InStage < kWalkFrames)
            {
                Press(ctx.Input, *approach.Return);
                return;
            }
            if ((At == Stage::Walking && InStage < kWalkFrames)
                || (At == Stage::Leaving && InStage < approach.LeaveFrames))
            {
                Hands hands = approach.Input;
                hands.Jump = At == Stage::Walking && InStage >= approach.JumpFrom && InStage < approach.JumpTo;
                Press(ctx.Input, hands);
                return;
            }
            const LinkCrossing* crossing = world.TryGet<LinkCrossing>(pawn);
            Outcomes.push_back(Outcome{ .Name = Approaches[Current].Name,
                                        .Crossed = crossed,
                                        .Arrival = Arrival,
                                        .End = centre,
                                        .Phase = crossing != nullptr ? crossing->Phase : CrossingPhase::Clear,
                                        .RecessReports = log != nullptr ? log->Stats.RecessTooShallow : 0,
                                        .CameBack = cameBack });
            Enter(++Current < Approaches.size() ? Stage::Placing : Stage::Finished);
        }
    };

    std::vector<Outcome> WalkApproaches(std::vector<Approach> approaches)
    {
        SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
        GameModuleLoader loader;
        std::string problem;
        LoadedModule module = loader.Load(TEST_FPS_MODULE_PATH, &problem);
        if (!module.IsValid())
        {
            ADD_FAILURE() << "module did not load: " << problem;
            return {};
        }
        EngineConfig config;
        GameConfigureContext configure{ .Config = config };
        module.Instance->OnConfigure(configure);
        config.Window.GraphicsApi = WindowGraphicsApi::None;
        config.Runtime.ApplicationShell = false;
        config.Runtime.ContentRoots = { SENCHA_REPO_ROOT "/templates/fps/assets" };
        config.Runtime.TargetFps = kFramesPerSecond;
        config.Console.UiEnabled = false;
        config.Debug.ConsoleLogging = false;

        ConsoleStartupScript startup;
        startup.Add(ConsoleCommandLine{ .Args = { "world", "portal_demo" } });
        std::optional<Engine> engine;
        engine.emplace(std::move(config));
        engine->SetStartupScript(std::move(startup));
        ApproachProbe& probe = engine->Schedule().Register<ApproachProbe>();
        probe.Host = &*engine;
        const std::size_t count = approaches.size();
        probe.Approaches = std::move(approaches);
        EXPECT_EQ(engine->Run(*module.Instance), 0);
        std::vector<Outcome> outcomes = probe.Outcomes;
        engine->Shutdown();
        engine.reset();
        EXPECT_EQ(outcomes.size(), count) << "the run ended before every approach was walked";
        return outcomes;
    }

    // An aperture as the pawn meets it: where its centre line starts, the
    // in-plane direction lateral offsets run along, and the input that walks in.
    struct ApertureApproach
    {
        std::string Name;
        Vec3d Start = Vec3d::Zero();
        Vec3d Lateral = Vec3d::Zero();
        // From the start towards the aperture.
        Vec3d Ahead = Vec3d::Zero();
        Hands Straight{};
        // Turns the walk slightly towards +Lateral.
        Hands Angled{};
        Hands AngledBack{};
        // Walks at 45 degrees towards +Lateral.
        Hands Diagonal{};
        Hands DiagonalBack{};
    };

    std::vector<Approach> AcrossTheWidth(const ApertureApproach& aperture)
    {
        std::vector<Approach> approaches;
        for (const float offset : { 0.0f, 0.3f, -0.3f, 0.5f, -0.5f, 0.65f, -0.65f, 0.7f, -0.7f })
            approaches.push_back(Approach{ .Name = std::format("{} offset {:+.2f}", aperture.Name, offset),
                                           .Start = aperture.Start + aperture.Lateral * offset,
                                           .Input = aperture.Straight });
        for (const float offset : { 0.5f, -0.5f })
        {
            approaches.push_back(Approach{ .Name = std::format("{} offset {:+.2f} angled out", aperture.Name, offset),
                                           .Start = aperture.Start + aperture.Lateral * offset,
                                           .Input = offset > 0.0f ? aperture.Angled : aperture.AngledBack });
            approaches.push_back(Approach{ .Name = std::format("{} offset {:+.2f} angled in", aperture.Name, offset),
                                           .Start = aperture.Start + aperture.Lateral * offset,
                                           .Input = offset > 0.0f ? aperture.AngledBack : aperture.Angled });
        }
        for (const float arrive : { 0.0f, 0.5f, -0.5f, 0.8f, -0.8f })
            for (const bool towardsPlus : { true, false })
            {
                const float travel = towardsPlus ? 1.5f : -1.5f;
                approaches.push_back(
                    Approach{ .Name = std::format("{} diagonal {} arriving {:+.2f}", aperture.Name,
                                                  towardsPlus ? "+" : "-", arrive),
                              .Start = aperture.Start + aperture.Ahead * 0.5f + aperture.Lateral * (arrive - travel),
                              .Input = towardsPlus ? aperture.Diagonal : aperture.DiagonalBack });
            }
        for (const float offset : { 0.0f, 0.7f })
            for (const int jumpAt : { 10, 90 })
                approaches.push_back(Approach{ .Name = std::format("{} offset {:+.2f} jumping at {}", aperture.Name,
                                                                   offset, jumpAt),
                                               .Start = aperture.Start + aperture.Lateral * offset,
                                               .Input = aperture.Straight,
                                               .JumpFrom = jumpAt,
                                               .JumpTo = jumpAt + 4 });
        return approaches;
    }

    void ExpectEveryApproachCrosses(const ApertureApproach& aperture)
    {
        const std::vector<Outcome> outcomes = WalkApproaches(AcrossTheWidth(aperture));
        for (const Outcome& outcome : outcomes)
        {
            EXPECT_EQ(outcome.RecessReports, 0u) << outcome.Name << ": reported a recess it can pass as too shallow";
            EXPECT_TRUE(outcome.Crossed) << outcome.Name << ": stopped at (" << outcome.End.X << ", " << outcome.End.Y
                                         << ", " << outcome.End.Z << ") phase "
                                         << static_cast<int>(outcome.Phase);
            if (!outcome.Crossed)
                continue;
            EXPECT_GT((outcome.End - outcome.Arrival).Magnitude(), 0.5f)
                << outcome.Name << ": arrived at (" << outcome.Arrival.X << ", " << outcome.Arrival.Y << ", "
                << outcome.Arrival.Z << ") and stayed at (" << outcome.End.X << ", " << outcome.End.Y << ", "
                << outcome.End.Z << ")";
            EXPECT_EQ(outcome.Phase, CrossingPhase::Clear) << outcome.Name << ": never cleared the exit";
        }
    }

    // The pawn faces north (-Z) at every start; stick X turns towards +X.
    constexpr float kTurn = 0.15f;
}

TEST(FpsPortalDemo, TheRoomArchCrossesFromAcrossItsWidth)
{
    ExpectEveryApproachCrosses({ .Name = "room arch",
                                 .Start = { 0.0f, 0.95f, -5.8f },
                                 .Lateral = { 1.0f, 0.0f, 0.0f },
                                 .Ahead = { 0.0f, 0.0f, -1.0f },
                                 .Straight = { .Forward = true },
                                 .Angled = { .StickX = kTurn, .StickY = 1.0f },
                                 .AngledBack = { .StickX = -kTurn, .StickY = 1.0f },
                                 .Diagonal = { .Forward = true, .Right = true },
                                 .DiagonalBack = { .Forward = true, .Left = true } });
}

TEST(FpsPortalDemo, TheRoomEndCrossesFromAcrossItsWidth)
{
    ExpectEveryApproachCrosses({ .Name = "room end",
                                 .Start = { 200.0f, 0.95f, 4.0f },
                                 .Lateral = { 1.0f, 0.0f, 0.0f },
                                 .Ahead = { 0.0f, 0.0f, 1.0f },
                                 .Straight = { .Back = true },
                                 .Angled = { .StickX = kTurn, .StickY = -1.0f },
                                 .AngledBack = { .StickX = -kTurn, .StickY = -1.0f },
                                 .Diagonal = { .Back = true, .Right = true },
                                 .DiagonalBack = { .Back = true, .Left = true } });
}

TEST(FpsPortalDemo, TheTurningArchCrossesFromAcrossItsWidth)
{
    ExpectEveryApproachCrosses({ .Name = "turning arch",
                                 .Start = { 10.0f, 0.95f, -3.8f },
                                 .Lateral = { 1.0f, 0.0f, 0.0f },
                                 .Ahead = { 0.0f, 0.0f, -1.0f },
                                 .Straight = { .Forward = true },
                                 .Angled = { .StickX = kTurn, .StickY = 1.0f },
                                 .AngledBack = { .StickX = -kTurn, .StickY = 1.0f },
                                 .Diagonal = { .Forward = true, .Right = true },
                                 .DiagonalBack = { .Forward = true, .Left = true } });
}

TEST(FpsPortalDemo, TheHallEndCrossesFromAcrossItsWidth)
{
    // Walking west, stick up turns towards -Z.
    ExpectEveryApproachCrosses({ .Name = "hall end",
                                 .Start = { 400.0f, 0.95f, 0.0f },
                                 .Lateral = { 0.0f, 0.0f, 1.0f },
                                 .Ahead = { -1.0f, 0.0f, 0.0f },
                                 .Straight = { .Left = true },
                                 .Angled = { .StickX = -1.0f, .StickY = -kTurn },
                                 .AngledBack = { .StickX = -1.0f, .StickY = kTurn },
                                 .Diagonal = { .Back = true, .Left = true },
                                 .DiagonalBack = { .Forward = true, .Left = true } });
}

// Out of the turning arch into the hall, then straight back the way it came:
// the moment it arrives, or a few frames on, it crosses back to the courtyard.
TEST(FpsPortalDemo, TurningStraightBackOutOfTheTurningArchCrossesBack)
{
    std::vector<Approach> approaches;
    for (const int leave : { 0, 1, 10 })
        for (const int rest : { 0, 30 })
            approaches.push_back(Approach{ .Name = std::format("leave {} rest {}", leave, rest),
                                           .Start = { 10.0f, 0.95f, -3.8f },
                                           .Input = { .Forward = true },
                                           .LeaveFrames = leave,
                                           .RestFrames = rest,
                                           .Return = Hands{ .Back = true } });
    for (const Outcome& outcome : WalkApproaches(std::move(approaches)))
    {
        ASSERT_TRUE(outcome.Crossed) << outcome.Name;
        EXPECT_TRUE(outcome.CameBack) << outcome.Name << ": held at (" << outcome.End.X << ", " << outcome.End.Y
                                      << ", " << outcome.End.Z << ") phase " << static_cast<int>(outcome.Phase);
    }
}
#endif
