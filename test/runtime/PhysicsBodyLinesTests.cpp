// physics.debug.draw: every body as it is this moment, and in its place the parts of a posed character.

#include "PosedFigures.h"

#include <core/console/ConsoleRegistry.h>
#include <debug/DebugLines.h>
#include <debug/PhysicsBodyLines.h>
#include <input/InputFrame.h>
#include <physics/BodyPrimitives.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>

using namespace PosedFigures;

namespace
{
struct Drawing
{
    Fixture Scene;
    ConsoleRegistry Console;
    PhysicsBodyLinesSystem Lines{ Console, Scene.Simulation() };
    InputFrame Input;

    void Frame()
    {
        FrameUpdateContext frame{ .Config = Scene.Config, .Runtime = Scene.Runtime, .Input = Input, .Presentation = {},
                                  .Entities = Scene.Entities, .Partitions = Scene.Partitions };
        Lines.FrameUpdate(frame);
    }

    const DebugLineList& Drawn()
    {
        DebugLineChannels& channels = Scene.Entities.GetResource<DebugLineChannels>();
        return channels.Lines(channels.Channel("physics"));
    }

    // The farthest anything of this colour reaches along -Z.
    float FarthestAhead(const Vec4& color)
    {
        float farthest = 0.0f;
        for (const DebugLine& line : Drawn().OnTop())
            if (line.Color == color)
                farthest = std::min({ farthest, line.From.Z, line.To.Z });
        return farthest;
    }
};

const Vec4 kStruck = PhysicsBodyLineColor(
    { .Role = BodyPrimitiveRole::Character, .Collision = { .Meets = CollisionChannels::Shot } });
const Vec4 kPassed = PhysicsBodyLineColor({ .Role = BodyPrimitiveRole::Character, .Collision = { .Meets = 0 } });
} // namespace

TEST(PhysicsBodyLines, ShowThePartsOfACharacterWhereItsPoseHasThemAndOnlyWhileAsked)
{
    Drawing drawing;
    const EntityId someone = drawing.Scene.Figure();
    drawing.Scene.RunTicks(3);
    drawing.Frame();
    EXPECT_FALSE(drawing.Scene.Entities.HasResource<DebugLineChannels>());

    drawing.Console.FindCVar("physics.debug.draw")->CurrentValue = true;
    drawing.Frame();
    EXPECT_NEAR(drawing.FarthestAhead(kStruck), -0.2f, 0.01f) << "the chest";
    EXPECT_NEAR(drawing.FarthestAhead(kPassed), -0.4f, 0.01f) << "the capsule, which shots now pass";

    drawing.Scene.Lunge(someone);
    drawing.Scene.RunTicks(30);
    drawing.Frame();
    EXPECT_NEAR(drawing.FarthestAhead(kStruck), kLungedHead.Z - 0.2f, 0.01f);
    EXPECT_NEAR(drawing.FarthestAhead(kPassed), -0.4f, 0.01f);
}

TEST(PhysicsBodyLines, ABodyIsColouredByWhatItIs)
{
    const auto colorOf = [](BodyPrimitive primitive) { return PhysicsBodyLineColor(primitive); };
    const Vec4 still = colorOf({ .Motion = BodyMotion::Static });
    const Vec4 moved = colorOf({ .Motion = BodyMotion::Kinematic });
    const Vec4 loose = colorOf({ .Motion = BodyMotion::Dynamic });
    const Vec4 sensor = colorOf({ .Role = BodyPrimitiveRole::Sensor });
    const std::array colors{ still, moved, loose, sensor, kStruck, kPassed,
                             colorOf({ .Motion = BodyMotion::Dynamic, .Asleep = true }) };
    for (std::size_t i = 0; i < colors.size(); ++i)
        for (std::size_t j = i + 1; j < colors.size(); ++j)
            EXPECT_NE(colors[i], colors[j]) << i << " and " << j;
}
