#pragma once

// The fps pawn walked headless from given starts through the template's real
// module and input path, and where each walk ended. Every stage is timed in
// fixed ticks, so a walk ends alike at any frame rate.

#include "FpsLevelRun.h"

#include <controller/LookOrientation.h>
#include <ecs/World.h>
#include <input/InputControl.h>
#include <input/InputFrame.h>
#include <movement/LinkCrossingLog.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/LinkCrossing.h>
#include <participant/LocalControl.h>
#include <physics/CharacterMoverPool.h>
#include <physics/PhysicsStepSystem.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#if defined(TEST_FPS_MODULE_PATH)
namespace FpsApproachWalk
{
    inline constexpr double kFramesPerSecond = 240.0;
    inline constexpr int kBootTicks = 30;
    inline constexpr int kSettleTicks = 8;
    // Two metres at a walk takes well under a second; a pawn still short after this is stuck.
    inline constexpr int kWalkTicks = 120;
    // Then on out of the exit for half a second, which takes even a jumping pawn clear of it.
    inline constexpr int kLeaveTicks = 30;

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
        bool Fire = false;
    };

    struct Approach
    {
        std::string Name;
        Vec3d Start = Vec3d::Zero();
        Hands Input{};
        AimAngles Look{};
        // The walk ticks during which jump is held, if any.
        int JumpFrom = -1;
        int JumpTo = -1;
        // Ticks the input stays held after crossing, then the ticks it rests
        // before walking back with Return, when there is one.
        int LeaveTicks = kLeaveTicks;
        int RestTicks = 0;
        std::optional<Hands> Return{};
    };

    struct Outcome
    {
        std::string Name;
        bool Crossed = false;
        Vec3d Arrival = Vec3d::Zero();
        Vec3d End = Vec3d::Zero();
        CrossingPhase Phase = CrossingPhase::Clear;
        bool CameBack = false;
        std::uint64_t Crossings = 0;
        Vec3d Velocity = Vec3d::Zero();
    };

    inline void Press(InputFrame& input, const Hands& hands)
    {
        static const InputControl w = *ParseInputControl("key.w");
        static const InputControl s = *ParseInputControl("key.s");
        static const InputControl a = *ParseInputControl("key.a");
        static const InputControl d = *ParseInputControl("key.d");
        static const InputControl space = *ParseInputControl("key.space");
        static const InputControl trigger = *ParseInputControl("mouse.left");
        input.SetButton(w, hands.Forward);
        input.SetButton(s, hands.Back);
        input.SetButton(a, hands.Left);
        input.SetButton(d, hands.Right);
        input.SetButton(space, hands.Jump);
        input.SetButton(trigger, hands.Fire);
        input.GamepadConnected = true;
        // Stick up reads negative; the profile inverts it into forward.
        input.GamepadAxes[static_cast<std::size_t>(GamepadAxis::LeftX)] = hands.StickX;
        input.GamepadAxes[static_cast<std::size_t>(GamepadAxis::LeftY)] = -hands.StickY;
    }

    // Places the pawn looking as asked, north unless it says, at each approach's start, lets it settle, then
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
        std::uint64_t Ticks = 0;
        std::uint64_t StageStart = 0;
        int Frames = 0;
        EntityId Pawn;
        std::uint64_t CommitsBefore = 0;
        Vec3d Arrival = Vec3d::Zero();

        [[nodiscard]] int InStage() const { return static_cast<int>(Ticks - StageStart); }

        void Enter(Stage stage)
        {
            At = stage;
            StageStart = Ticks;
        }

        void FixedLogic(FixedLogicContext& ctx)
        {
            ++Ticks;
            if (At != Stage::Placing)
                return;
            CharacterMoverPool& movers = Host->Schedule().Get<PhysicsStepSystem>()->GetCharacterMovers();
            PlaceCharacterCentre(ctx.Entities, &movers, Pawn, Approaches[Current].Start, CharacterPlacement::Snapped);
            if (LookOrientation* look = ctx.Entities.TryGet<LookOrientation>(Pawn))
                ApplyLook(*look, Approaches[Current].Look.Yaw, Approaches[Current].Look.Pitch);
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
            {
                StageStart = Ticks;
                return;
            }
            Pawn = pawn;
            const LinkCrossings* log = world.TryGetResource<LinkCrossings>();
            const std::uint64_t commits = log != nullptr ? log->Stats.Commits : 0;
            switch (At)
            {
            case Stage::Booting:
                if (InStage() >= kBootTicks)
                    Enter(Stage::Placing);
                return;
            case Stage::Placing: return;
            case Stage::Settling:
                if (InStage() >= kSettleTicks)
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
            if (At == Stage::Leaving && InStage() >= approach.LeaveTicks && approach.Return)
                Enter(Stage::Resting);
            if (At == Stage::Resting && InStage() >= approach.RestTicks)
                Enter(Stage::Returning);
            const bool cameBack = commits > CommitsBefore + 1;
            if (At == Stage::Resting)
                return;
            if (At == Stage::Returning && !cameBack && InStage() < kWalkTicks)
            {
                Press(ctx.Input, *approach.Return);
                return;
            }
            if ((At == Stage::Walking && InStage() < kWalkTicks)
                || (At == Stage::Leaving && InStage() < approach.LeaveTicks))
            {
                Hands hands = approach.Input;
                const int walked = InStage();
                hands.Jump = At == Stage::Walking && walked >= approach.JumpFrom && walked < approach.JumpTo;
                Press(ctx.Input, hands);
                return;
            }
            const LinkCrossing* crossing = world.TryGet<LinkCrossing>(pawn);
            Outcomes.push_back(Outcome{ .Name = Approaches[Current].Name,
                                        .Crossed = crossed,
                                        .Arrival = Arrival,
                                        .End = centre,
                                        .Phase = crossing != nullptr ? crossing->Phase : CrossingPhase::Clear,
                                        .CameBack = cameBack,
                                        .Crossings = commits - CommitsBefore,
                                        .Velocity = world.TryGet<KinematicState>(pawn)->Velocity });
            Enter(++Current < Approaches.size() ? Stage::Placing : Stage::Finished);
        }
    };

    // Walks each approach in turn in one run of the fps template on `world`.
    inline std::vector<Outcome> WalkApproaches(std::string world, std::vector<Approach> approaches,
                                               double framesPerSecond = kFramesPerSecond)
    {
        const std::size_t count = approaches.size();
        std::vector<Outcome> outcomes;
        RunFpsLevel<ApproachProbe>(
            LevelReference{ .Kind = LevelKind::World, .Name = std::move(world) }, framesPerSecond,
            [&](ApproachProbe& probe) { probe.Approaches = std::move(approaches); },
            [&](const ApproachProbe& probe) { outcomes = probe.Outcomes; });
        EXPECT_EQ(outcomes.size(), count) << "the run ended before every approach was walked";
        return outcomes;
    }
}
#endif
