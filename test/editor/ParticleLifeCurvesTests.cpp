// Curve lanes draw exactly what the runtime bakes; a dragged key is one step on
// release and nothing otherwise; keys stay in order; adding and removing a key
// are steps that never leave a curve without one.

#include "ParticleAuthoringFixture.h"

#include "authoring/ParticleEmitterEdits.h"
#include "authoring/ParticleLifeCurves.h"
#include "data/JsonObjectEdit.h"

#include <particles/ParticleEffect.h>

namespace
{
const Rect2d kArea(20.0f, 30.0f, 300.0f, 228.0f);

struct ParticleLifeCurvesTest : ParticleAuthoringFixture
{
    std::unique_ptr<ParticleLifeCurves> Curves;

    void SetUp() override
    {
        ParticleAuthoringFixture::SetUp();
        Curves = std::make_unique<ParticleLifeCurves>(*Bench);
        Curves->Place(kArea);
    }

    [[nodiscard]] ParticleEffect Compiled() const
    {
        ParticleEffect effect;
        std::vector<AssetRef> dependencies;
        std::string error;
        EXPECT_TRUE(CompileParticleEffect(Data(), effect, dependencies, error)) << error;
        return effect;
    }

    [[nodiscard]] const ParticleLifeLane* FindLane(ParticleLifeCurve curve)
    {
        for (const ParticleLifeLane& lane : Curves->Lanes())
            if (lane.Curve == curve)
                return &lane;
        return nullptr;
    }

    [[nodiscard]] const ParticleLifeLane& Lane(ParticleLifeCurve curve)
    {
        const ParticleLifeLane* lane = FindLane(curve);
        EXPECT_NE(lane, nullptr);
        return *lane;
    }

    [[nodiscard]] Vec2d KeyPoint(ParticleLifeCurve curve, std::size_t index)
    {
        const ParticleLifeLane& lane = Lane(curve);
        if (curve == ParticleLifeCurve::Color)
            return Vec2d(lane.Frame.Region.Min().X + lane.Stops[index].At * lane.Frame.Region.Width(),
                         lane.Frame.Region.Max().Y);
        return CurvePointOf(lane.Frame, lane.Keys[index].At, lane.Keys[index].Value);
    }

    [[nodiscard]] const JsonValue& CurveJson(std::size_t emitter, std::string_view member) const
    {
        return *FindMember(*ParticleEmitterAt(Data(), emitter), member);
    }
};
} // namespace

TEST_F(ParticleLifeCurvesTest, EachLaneDrawsWhatTheRuntimeBakes)
{
    for (const std::size_t emitter : { std::size_t{ 0 }, std::size_t{ 1 } })
    {
        Bench->SelectEmitter(emitter);
        const ParticleEffect effect = Compiled();
        const ParticleEmitterDefinition& compiled = effect.Emitters[emitter];
        const std::vector<ParticleLifeLane>& lanes = Curves->Lanes();
        ASSERT_EQ(lanes.size(), 3u);
        EXPECT_EQ(lanes[0].Values.Samples, compiled.SizeOverLife.Samples) << "emitter " << emitter;
        EXPECT_EQ(lanes[1].Values.Samples, compiled.OpacityOverLife.Samples) << "emitter " << emitter;
        EXPECT_EQ(lanes[2].Colors.Samples, compiled.ColorOverLife.Samples) << "emitter " << emitter;
        for (int step = 0; step <= 1000; ++step)
        {
            const float life = static_cast<float>(step) / 1000.0f;
            EXPECT_EQ(lanes[0].Values.Evaluate(life), compiled.SizeOverLife.Evaluate(life)) << life;
            EXPECT_EQ(lanes[1].Values.Evaluate(life), compiled.OpacityOverLife.Evaluate(life)) << life;
            EXPECT_EQ(lanes[2].Colors.Evaluate(life), compiled.ColorOverLife.Evaluate(life)) << life;
        }
        const std::vector<CurveLaneView> views = Curves->Views();
        ASSERT_EQ(views[0].Values.size(), ParticleLifeCurves::kColumns);
        for (std::size_t column = 0; column < ParticleLifeCurves::kColumns; ++column)
            EXPECT_EQ(views[0].Values[column],
                      compiled.SizeOverLife.Evaluate((static_cast<float>(column) + 0.5f) / ParticleLifeCurves::kColumns));
    }
}

TEST_F(ParticleLifeCurvesTest, ADraggedKeyIsOneStepWhenLetGo)
{
    const std::string before = Text();
    const Vec2d start = KeyPoint(ParticleLifeCurve::Size, 1);
    ASSERT_TRUE(Curves->Press(start));
    ASSERT_TRUE(Curves->IsDragging());
    EXPECT_EQ(Curves->SelectedKeyPath(), "$.data.emitters[0].size_over_life[1]");
    for (int step = 1; step <= 5; ++step)
        Curves->Drag(start + Vec2d(4.0f * static_cast<float>(step), -3.0f * static_cast<float>(step)));
    Curves->Release();
    EXPECT_FALSE(Curves->IsDragging());
    const JsonValue& moved = CurveJson(0, "size_over_life").AsArray()[1];
    EXPECT_GT(FindMember(moved, "at")->AsNumber(), 0.4);
    EXPECT_GT(FindMember(moved, "value")->AsNumber(), 2.5);
    Sources.Undo();
    EXPECT_EQ(Text(), before) << "the whole drag is one step";
    EXPECT_FALSE(Sources.CanUndo());
}

TEST_F(ParticleLifeCurvesTest, ADragEndedAnyOtherWayKeepsNothing)
{
    const std::string before = Text();
    const Vec2d start = KeyPoint(ParticleLifeCurve::Size, 1);
    ASSERT_TRUE(Curves->Press(start));
    Curves->Drag(start + Vec2d(30.0f, -20.0f));
    ASSERT_NE(Text(), before) << "a drag previews in the document";
    Curves->Cancel();
    EXPECT_EQ(Text(), before);
    EXPECT_FALSE(Sources.CanUndo());

    ASSERT_TRUE(Curves->Press(start));
    Curves->Drag(start + Vec2d(30.0f, -20.0f));
    Sources.CancelEdits();
    EXPECT_EQ(Text(), before) << "Escape or a lost focus cancels the document's edit";
    EXPECT_FALSE(Curves->IsDragging()) << "and the drag knows it ended";
    Curves->Release();
    EXPECT_FALSE(Sources.CanUndo()) << "a release after the cancel is no step";
}

TEST_F(ParticleLifeCurvesTest, ADraggedKeyNeverPassesItsNeighbours)
{
    const Vec2d start = KeyPoint(ParticleLifeCurve::Size, 1);
    ASSERT_TRUE(Curves->Press(start));
    Curves->Drag(Vec2d(kArea.Max().X + 200.0f, start.Y));
    Curves->Release();
    const JsonValue::Array& keys = CurveJson(0, "size_over_life").AsArray();
    EXPECT_LT(FindMember(keys[1], "at")->AsNumber(), FindMember(keys[2], "at")->AsNumber());
    EXPECT_TRUE(Bench->Effect()->IsSemanticallyValid()) << "the compiler's order holds";

    Bench->SelectEmitter(1);
    const Vec2d stop = KeyPoint(ParticleLifeCurve::Color, 0);
    ASSERT_TRUE(Curves->Press(stop));
    Curves->Drag(stop + Vec2d(500.0f, 0.0f));
    Curves->Release();
    const JsonValue::Array& stops = CurveJson(1, "color_over_life").AsArray();
    EXPECT_LT(FindMember(stops[0], "at")->AsNumber(), FindMember(stops[1], "at")->AsNumber());
    EXPECT_EQ(FindMember(stops[0], "color")->AsArray().size(), 3u) << "a stop's colour is untouched by its drag";
}

TEST_F(ParticleLifeCurvesTest, AddingAndRemovingAKeyAreSteps)
{
    Bench->SelectEmitter(0);
    const ParticleLifeLane& opacity = Lane(ParticleLifeCurve::Opacity);
    ASSERT_TRUE(opacity.Keys.empty()) << "the flash leaves its opacity at the default";
    const Vec2d middle = CurvePointOf(opacity.Frame, 0.5f, 0.25f);
    ASSERT_TRUE(Curves->Insert(middle));
    const JsonValue::Array& added = CurveJson(0, "opacity_over_life").AsArray();
    ASSERT_EQ(added.size(), 3u) << "the default stated at both ends, then the new key";
    EXPECT_DOUBLE_EQ(FindMember(added[0], "value")->AsNumber(), 1.0);
    EXPECT_NEAR(FindMember(added[1], "value")->AsNumber(), 0.25, 0.01);
    EXPECT_EQ(Curves->SelectedKeyPath(), "$.data.emitters[0].opacity_over_life[1]");
    EXPECT_TRUE(Bench->Effect()->IsSemanticallyValid());
    Sources.Undo();
    EXPECT_EQ(FindMember(*ParticleEmitterAt(Data(), 0), "opacity_over_life"), nullptr);
    Sources.Redo();
    ASSERT_TRUE(Curves->Remove(KeyPoint(ParticleLifeCurve::Opacity, 1)));
    EXPECT_EQ(CurveJson(0, "opacity_over_life").AsArray().size(), 2u);
    ASSERT_TRUE(Curves->Remove(KeyPoint(ParticleLifeCurve::Opacity, 1)));
    EXPECT_FALSE(Curves->Remove(KeyPoint(ParticleLifeCurve::Opacity, 0))) << "a curve keeps its last key";
    EXPECT_EQ(CurveJson(0, "opacity_over_life").AsArray().size(), 1u);
}

TEST_F(ParticleLifeCurvesTest, AMeshEmitterIsOfferedNoOpacityLaneUnlessItStatesOneTheCompilerRefuses)
{
    Bench->SelectEmitter(0);
    ASSERT_TRUE(Bench->Edit([](JsonValue& data) {
        JsonValue& flash = FindMember(data, "emitters")->AsArray()[0];
        SetMember(flash, "render", JsonValue("mesh"));
        SetMember(flash, "mesh", JsonValue("asset://meshes/chunk.smesh"));
        return true;
    }));
    EXPECT_EQ(FindLane(ParticleLifeCurve::Opacity), nullptr) << "a mesh particle is opaque";
    ASSERT_EQ(Curves->Lanes().size(), 2u);
    EXPECT_EQ(Curves->Lanes()[0].Curve, ParticleLifeCurve::Size);
    EXPECT_EQ(Curves->Lanes()[1].Curve, ParticleLifeCurve::Color);
    EXPECT_GE(Curves->Lanes()[1].Frame.Region.Min().Y, Curves->Lanes()[0].Frame.Region.Max().Y)
        << "the lanes left share the area";

    ASSERT_TRUE(Bench->Edit([](JsonValue& data) {
        JsonValue& flash = FindMember(data, "emitters")->AsArray()[0];
        SetMember(flash, "opacity_over_life",
                  JsonValue(JsonValue::Array{ JsonValue(JsonValue::Object{ { "at", JsonValue(0.0) }, { "value", JsonValue(0.5) } }) }));
        return true;
    }));
    EXPECT_FALSE(Bench->Effect()->IsSemanticallyValid()) << "the compiler refuses a see-through mesh";
    EXPECT_NE(FindLane(ParticleLifeCurve::Opacity), nullptr) << "so the curve it refuses stays where it can be fixed";
}

TEST_F(ParticleLifeCurvesTest, ChangingEmitterEndsADragAndItsPick)
{
    const std::string before = Text();
    const Vec2d start = KeyPoint(ParticleLifeCurve::Size, 1);
    ASSERT_TRUE(Curves->Press(start));
    Curves->Drag(start + Vec2d(10.0f, -10.0f));
    Curves->Cancel();
    Bench->SelectEmitter(1);
    EXPECT_FALSE(Curves->Selected()) << "a key picked on one emitter is not picked on the next";
    EXPECT_EQ(Text(), before);
}
