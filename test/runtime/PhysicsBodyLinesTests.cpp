// physics.debug.draw: every body as it is this moment, and in its place the parts of a posed character.

#include "CapturedLog.h"
#include "PosedFigures.h"

#include <camera/PresentedFrame.h>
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
    PhysicsBodyLinesSystem Lines{ Console, Scene.Simulation(), &Scene.Logging.GetLogger<PhysicsBodyLinesSystem>() };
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

TEST(PhysicsBodyLines, WhatIsNearestTheEyeIsDrawnUntilTheLinesRunOutAndTheRestIsSaidOnce)
{
    constexpr std::size_t linesOfABox = 12;
    constexpr std::size_t most = kMostPhysicsBodyLines / linesOfABox;
    static_assert(most * linesOfABox == kMostPhysicsBodyLines);
    Drawing drawing;
    CapturedLog& logged = drawing.Scene.Logging.AddSink<CapturedLog>();
    drawing.Console.FindCVar("physics.debug.draw")->CurrentValue = true;
    BodyDesc box;
    box.Shape = CollisionShape::MakeBox(Vec3d(0.5f, 0.5f, 0.5f));
    box.Layer = CollisionLayer::Static;
    const auto place = [&](std::size_t i) {
        box.Position = Vec3d(static_cast<float>(i) * 2.0f, 0.0f, 0.0f);
        return drawing.Scene.Simulation().AddBody(box);
    };
    for (std::size_t i = 0; i < most; ++i)
        ASSERT_TRUE(place(i).IsValid());
    const auto reach = [&] {
        const auto [least, greatest] = std::ranges::minmax(drawing.Drawn().OnTop(), {}, [](const DebugLine& line) { return line.From.X; });
        return std::pair(least.From.X, greatest.From.X);
    };
    const float last = static_cast<float>(most) * 2.0f;

    drawing.Frame();
    EXPECT_EQ(drawing.Drawn().OnTop().size(), kMostPhysicsBodyLines);
    EXPECT_EQ(drawing.Lines.LeftOut(), 0u);

    const PhysicsBodyId oneMore = place(most);
    drawing.Frame();
    drawing.Frame();
    EXPECT_EQ(drawing.Drawn().OnTop().size(), kMostPhysicsBodyLines);
    EXPECT_EQ(drawing.Lines.LeftOut(), 1u);
    EXPECT_EQ(logged.Count(LogLevel::Warning, "physics.debug.draw"), 1u) << "not on every frame";
    EXPECT_LT(reach().second, last - 1.0f) << "the one farthest from the eye";

    PresentedFrame seen;
    seen.Valid = true;
    seen.View.Pose.Position = Vec3d(last, 0.0f, 0.0f);
    drawing.Scene.Entities.SetResource(seen);
    drawing.Frame();
    EXPECT_GT(reach().first, 1.0f) << "which is another now";
    EXPECT_GT(reach().second, last - 1.0f);

    drawing.Scene.Simulation().RemoveBody(oneMore);
    drawing.Frame();
    EXPECT_EQ(drawing.Lines.LeftOut(), 0u);
}
