// What clips make of a joint: the fan or cone it is guessed as, how far they use it, and how far past its limit.

#include "PlainBody.h"

#include "authoring/AnatomyBends.h"
#include "authoring/AnatomyFit.h"
#include "authoring/AnatomyNames.h"
#include "authoring/AnatomyProblems.h"

#include <math/Angle.h>
#include <math/geometry/3d/UnitOr.h>

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <string>
#include <vector>

namespace
{
const Vec3d kPin(1.0f, 0.0f, 0.0f);

PosedMoments Moments(const std::vector<AnimationClipData>& clips)
{
    std::vector<NamedClip> played;
    for (const AnimationClipData& clip : clips)
    {
        const std::string number = std::to_string(played.size() + 1);
        played.push_back({ .Name = "clip " + number, .Path = "asset://clip" + number + ".sanim", .Clip = &clip });
    }
    return MomentsOf(PlainBody::Skeleton(), played);
}

std::vector<Quatf> ShinTurns(const std::vector<AnimationClipData>& clips)
{
    return TurnsAgainst(Moments(clips), PlainBody::IndexOf("shin_l"), PlainBody::IndexOf("thigh_l"));
}

std::vector<AnatomyProblem> ProblemsWith(const AnatomyData& body, const PosedMoments& moments)
{
    std::vector<std::optional<std::uint16_t>> bones;
    for (const AnatomyPart& part : body.Parts)
        bones.emplace_back(PlainBody::IndexOf(part.Bone));
    return ProblemsOf(body, bones, BendsUsed(body, bones, moments), moments);
}

AnatomyData KneeHeldTo(float degrees)
{
    const AnatomyShape round{ .Shape = CollisionShape::MakeSphere(0.05f), .Region = {} };
    AnatomyData body;
    body.Parts.push_back({ .Name = "thigh_l", .Bone = "thigh_l", .Joint = {}, .Shapes = { round } });
    body.Parts.push_back({ .Name = "shin_l", .Bone = "shin_l", .HangsFrom = 0,
                           .Joint = { .Kind = AnatomyJointKind::Hinge, .Axis = kPin, .MinTurn = 0.0f,
                                      .MaxTurn = ToRadians(degrees) },
                           .Shapes = { round } });
    return body;
}

UsedBend Turned(float least, float most)
{
    UsedBend used;
    used.Least = ToRadians(least);
    used.Most = ToRadians(most);
    return used;
}
} // namespace

TEST(AnatomyBends, AKneeThatTurnsAboutOneAxisIsAHingeWithRoomToSpare)
{
    const AnatomyJoint knee = GuessedJoint(Vec3d::Up(), ShinTurns({ PlainBody::Bending("shin_l", kPin, 1.5f) }));
    EXPECT_EQ(knee.Kind, AnatomyJointKind::Hinge);
    EXPECT_GT(knee.Axis.Dot(kPin), 0.999f);
    EXPECT_GT(knee.MaxTurn, 1.5f);
    EXPECT_LT(knee.MaxTurn, 1.5f + ToRadians(20.0f));
    EXPECT_LE(knee.MinTurn, 0.0f);
}

TEST(AnatomyBends, AJointThatTurnsBothWaysIsAConeAboutItsLimb)
{
    const AnatomyJoint hip = GuessedJoint(Vec3d::Up(), ShinTurns({ PlainBody::Bending("shin_l", kPin, 0.8f),
                                                                   PlainBody::Bending("shin_l", { 0.0f, 0.0f, 1.0f }, 0.8f) }));
    EXPECT_EQ(hip.Kind, AnatomyJointKind::Cone);
    EXPECT_GT(hip.Axis.Dot(Vec3d::Up()), 0.999f);
    EXPECT_GT(hip.Swing, 0.8f);
    EXPECT_TRUE(IsRound(hip)) << "it leans about as far each way";
}

TEST(AnatomyBends, AJointThatLeansFurtherOneWayIsAnOvalAlongIt)
{
    const Vec3d forward(0.0f, 0.0f, -1.0f);
    const std::vector<Quatf> turns = ShinTurns({ PlainBody::Bending("shin_l", kPin, 1.0f),
                                                 PlainBody::Bending("shin_l", forward, 0.35f) });
    const AnatomyJoint hip = GuessedJoint(Vec3d::Up(), turns);
    ASSERT_EQ(hip.Kind, AnatomyJointKind::Cone);
    EXPECT_GT(std::abs(hip.Toward.Dot(forward)), 0.999f) << "about the pin is toward or away from what is in front";
    EXPECT_NEAR(hip.Toward.Dot(hip.Axis), 0.0f, 1e-5f);
    EXPECT_GT(hip.Swing, 1.0f);
    EXPECT_GT(hip.SwingAcross, 0.35f);
    EXPECT_LT(hip.SwingAcross, 0.35f + ToRadians(16.0f));
    for (const Quatf& turn : turns)
        EXPECT_LT(PastSwing(SwingLimitOf(hip), LeanOf(turn, hip.Axis, hip.Toward)), 0.0f);
}

TEST(AnatomyBends, AJointNothingTurnsIsAModestCone)
{
    const AnatomyJoint still = GuessedJoint(Vec3d::Up(), {});
    EXPECT_EQ(still.Kind, AnatomyJointKind::Cone);
    EXPECT_GT(still.Swing, 0.0f);
    EXPECT_LT(still.Swing, ToRadians(60.0f));
    EXPECT_TRUE(IsRound(still));
}

TEST(AnatomyBends, ALimbHeldByAnotherTurnsAgainstItAndNotTheModel)
{
    const std::vector<AnimationClipData> clips{ PlainBody::Bending("thigh_l", kPin, 1.0f) };
    const UsedBend used = BendAbout(kPin, PlainTowardOf(kPin), ShinTurns(clips));
    EXPECT_NEAR(used.Most, 0.0f, 0.001f);
    EXPECT_NEAR(FurthestLeanOf(used.Leans), 0.0f, 0.002f);
}

TEST(AnatomyProblems, AKneeBentPastItsLimitSaysByHowMuchAndInWhichClipTheFurthest)
{
    const PosedMoments moments = Moments({ PlainBody::Bending("shin_l", kPin, ToRadians(90.0f)),
                                           PlainBody::Bending("shin_l", kPin, ToRadians(100.0f)),
                                           PlainBody::Bending("shin_l", kPin, ToRadians(85.0f)) });
    const std::vector<AnatomyProblem> tight = ProblemsWith(KneeHeldTo(80.0f), moments);
    ASSERT_EQ(tight.size(), 1u);
    EXPECT_EQ(tight.front().Part, 1u);
    EXPECT_EQ(tight.front().Text, "The left shin bends 20° past its limit, furthest in clip 2.");
    EXPECT_EQ(tight.front().OnPart, "Bends 20° past its limit, furthest in clip 2");
    EXPECT_TRUE(ProblemsWith(KneeHeldTo(105.0f), moments).empty());
    const ClipMoment& furthest = moments.When[tight.front().Past.At];
    EXPECT_EQ(furthest.Path, "asset://clip2.sanim");
    EXPECT_NEAR(furthest.Seconds, 1.0f, 0.001f) << "it bends the whole of its second";
}

TEST(AnatomyProblems, LessThanADegreePastALimitIsNotPastItAnywhere)
{
    const PosedMoments moments = Moments({ PlainBody::Bending("shin_l", kPin, ToRadians(90.0f)) });
    const UsedBend used = Turned(0.0f, 90.0f);
    EXPECT_FALSE(PastLimitsOf(KneeHeldTo(89.5f).Parts[1].Joint, used).On);
    EXPECT_TRUE(ProblemsWith(KneeHeldTo(89.5f), moments).empty());
    const PastLimits past = PastLimitsOf(KneeHeldTo(88.0f).Parts[1].Joint, used);
    EXPECT_TRUE(past.On);
    EXPECT_FALSE(past.Back);
    ASSERT_EQ(ProblemsWith(KneeHeldTo(88.0f), moments).size(), 1u);
    EXPECT_EQ(ProblemsWith(KneeHeldTo(88.0f), moments).front().OnPart,
              "Bends " + PastLimitText(past.On, moments)) << "as the band says it";
}

TEST(AnatomyBends, AHingeKeepsTheLeastRoomTheGameMakesOneWith)
{
    AnatomyJoint knee{ .Kind = AnatomyJointKind::Hinge, .Axis = kPin, .MinTurn = 0.0f, .MaxTurn = 1.0f };
    SetJointLimit(knee, &AnatomyJoint::MaxTurn, 0.0f);
    EXPECT_NEAR(ToDegrees(knee.MaxTurn), 1.0f, 0.01f);
    EXPECT_EQ(knee.MinTurn, 0.0f);
    SetJointLimit(knee, &AnatomyJoint::MinTurn, ToRadians(-5.0f));
    SetJointLimit(knee, &AnatomyJoint::MaxTurn, 0.0f);
    EXPECT_EQ(knee.MaxTurn, 0.0f) << "there is room behind it";
    SetJointLimit(knee, &AnatomyJoint::MinTurn, 0.0f);
    EXPECT_NEAR(ToDegrees(knee.MinTurn), -1.0f, 0.01f);

    AnatomyJoint hip{ .Kind = AnatomyJointKind::Cone, .Axis = kPin, .MinTurn = 0.0f, .MaxTurn = 1.0f, .Swing = 1.0f };
    SetJointLimit(hip, &AnatomyJoint::MaxTurn, 0.0f);
    EXPECT_EQ(hip.MaxTurn, 0.0f) << "a cone that does not twist is one the game makes";
}

TEST(AnatomyProblems, AWidenedJointAllowsAllThatIsUsedOfItAndNamesEachLimitItMoved)
{
    AnatomyJoint knee{ .Kind = AnatomyJointKind::Hinge, .Axis = kPin, .MinTurn = 0.0f, .MaxTurn = ToRadians(40.0f) };
    const UsedBend on = Turned(0.0f, 61.3f);
    EXPECT_EQ(WideningTexts(knee, WidenedTo(knee, on)), (std::vector<std::string>{ "40° → 62°" }));
    EXPECT_FALSE(PastLimitsOf(WidenedTo(knee, on), on).Furthest());
    EXPECT_EQ(WidenedTo(knee, on).MinTurn, 0.0f);

    const UsedBend both = Turned(-10.0f, 61.3f);
    EXPECT_EQ(WideningTexts(knee, WidenedTo(knee, both)),
              (std::vector<std::string>{ "bends 40° → 62°", "bends back 0° → 10°" }));
    const UsedBend inside = Turned(0.0f, 30.0f);
    EXPECT_TRUE(WideningTexts(knee, WidenedTo(knee, inside)).empty());
}

TEST(AnatomyProblems, AnOvalIsPastItsLimitByHowFarItIsPastItThatWay)
{
    const AnatomyJoint oval{ .Kind = AnatomyJointKind::Cone, .Axis = Vec3d::Up(), .Swing = ToRadians(60.0f),
                             .SwingAcross = ToRadians(20.0f), .Toward = Vec3d::Right() };
    const auto leaning = [](float degrees, float way) {
        return UsedBend{ .Leans = { { .Lean = { .Angle = ToRadians(degrees), .Way = way }, .At = 3 } } };
    };
    constexpr float kQuarter = 0.5f * std::numbers::pi_v<float>;
    EXPECT_FALSE(PastLimitsOf(oval, leaning(59.0f, 0.0f)).Lean);
    EXPECT_NEAR(ToDegrees(PastLimitsOf(oval, leaning(59.0f, kQuarter)).Lean.By), 39.0f, 0.1f);
    EXPECT_EQ(PastLimitsOf(oval, leaning(59.0f, kQuarter)).Lean.At, 3u);
    EXPECT_NEAR(ToDegrees(PastLimitsOf(oval, leaning(64.0f, 2.0f * kQuarter)).Lean.By), 4.0f, 0.1f);
}

TEST(AnatomyProblems, AWidenedConeStaysRoundIfItWasAndAnOvalMovesTheWidthThatCostsTheLeast)
{
    constexpr float kQuarter = 0.5f * std::numbers::pi_v<float>;
    const auto leaning = [](std::vector<AxisLean> leans) { return UsedBend{ .Leans = OutermostOf(leans) }; };
    const AnatomyJoint round = RoundCone(Vec3d::Up(), 0.0f, 0.0f, ToRadians(30.0f));
    const UsedBend across = leaning({ { .Angle = ToRadians(41.4f), .Way = kQuarter }, { .Angle = 0.1f, .Way = 0.0f } });
    EXPECT_EQ(WideningTexts(round, WidenedTo(round, across)), (std::vector<std::string>{ "30° → 42°" }));
    EXPECT_TRUE(IsRound(WidenedTo(round, across)));

    AnatomyJoint oval = round;
    oval.Swing = ToRadians(60.0f);
    EXPECT_EQ(WideningTexts(oval, WidenedTo(oval, across)), (std::vector<std::string>{ "30° → 42°" }));
    EXPECT_EQ(WidenedTo(oval, across).Swing, oval.Swing);
    const UsedBend everyWay = leaning({ { .Angle = ToRadians(70.0f), .Way = 0.0f }, { .Angle = ToRadians(35.0f), .Way = kQuarter },
                                        { .Angle = ToRadians(55.0f), .Way = 0.6f }, { .Angle = ToRadians(50.0f), .Way = -2.4f } });
    const AnatomyJoint widened = WidenedTo(oval, everyWay);
    EXPECT_FALSE(PastLimitsOf(widened, everyWay).Lean);
    EXPECT_GE(widened.Swing, ToRadians(70.0f));
    EXPECT_LT(ToDegrees(widened.Swing + widened.SwingAcross), 70.0f + 60.0f);
    EXPECT_EQ(WideningTexts(oval, widened).size(), 2u);
    EXPECT_EQ(WidenedTo(widened, everyWay), widened) << "once is enough";

    const AnatomyJoint dragged = RoundCone(Vec3d::Up(), 0.0f, 0.0f, ToRadians(37.4f));
    const UsedBend atItsEdge = leaning({ { .Angle = std::nextafter(dragged.Swing, 1.0f), .Way = 0.0f } });
    EXPECT_EQ(WidenedTo(dragged, atItsEdge), dragged) << "a hair past, which no one can see";
}

TEST(AnatomyProblems, AnOvalIsWidenedAsFarAsHalfATurnWhereThatCostsTheLeast)
{
    constexpr float kQuarter = 0.5f * std::numbers::pi_v<float>;
    const auto leaning = [](std::vector<AxisLean> leans) { return UsedBend{ .Leans = OutermostOf(leans) }; };
    AnatomyJoint wide = RoundCone(Vec3d::Up(), 0.0f, 0.0f, ToRadians(180.0f));
    wide.SwingAcross = ToRadians(40.0f);
    const AnatomyJoint crosswise = WidenedTo(wide, leaning({ { .Angle = ToRadians(60.0f), .Way = kQuarter } }));
    EXPECT_NEAR(ToDegrees(crosswise.Swing), 180.0f, 0.1f);
    EXPECT_NEAR(ToDegrees(crosswise.SwingAcross), 60.0f, 0.1f);

    // All but end over end, where each degree short of half a turn costs several the other way.
    wide.Swing = ToRadians(170.0f);
    const UsedBend over = leaning({ { .Angle = ToRadians(178.0f), .Way = ToRadians(1.0f) } });
    const AnatomyJoint widened = WidenedTo(wide, over);
    EXPECT_NEAR(ToDegrees(widened.Swing), 180.0f, 0.1f);
    EXPECT_LT(ToDegrees(widened.SwingAcross), 100.0f);
    EXPECT_FALSE(PastLimitsOf(widened, over).Lean);
}

TEST(AnatomyNames, AConesWidthsAreCalledByTheWayTheCharacterLeansInThem)
{
    const auto named = [](const Vec3d& axis, const Vec3d& toward) {
        const LeanNames names = LeanNamesOf(Quatf::Identity(), { .Axis = axis, .Toward = toward });
        return std::pair{ std::string(names.Toward), std::string(names.Across) };
    };
    using Names = std::pair<std::string, std::string>;
    EXPECT_EQ(named(Vec3d::Right(), Vec3d::Up()), (Names{ "up and down", "forward and back" })) << "an arm held out";
    EXPECT_EQ(named(Vec3d::Down(), Vec3d::Right()), (Names{ "side to side", "forward and back" })) << "a thigh";
    EXPECT_EQ(named(Vec3d::Down(), Vec3d(1.0f, 0.0f, 1.0f).Normalized()),
              (Names{ "forward and back", "side to side" }))
        << "turned half way between, and still two names";

    // The joint is written in its bone, and the words are the character's.
    const Quatf bone = Quatf::FromAxisAngle(Vec3d::Up(), 0.5f * std::numbers::pi_v<float>);
    EXPECT_EQ(std::string(LeanNamesOf(bone, { .Axis = Vec3d::Down(), .Toward = Vec3d::Right() }).Toward),
              "forward and back");
}

TEST(AnatomyBends, AnOvalIsTurnedByHowFarItIsFromThePlainWay)
{
    AnatomyJoint hip = RoundCone(UnitOr({ 1.0f, 2.0f, 3.0f }, Vec3d::Up()), 0.0f, 0.0f, 1.0f);
    EXPECT_NEAR(OvalTurnOf(hip), 0.0f, 1e-5f);
    for (const float turn : { -3.0f, -0.4f, 1.0f, 3.0f })
    {
        SetOvalTurn(hip, turn);
        EXPECT_NEAR(OvalTurnOf(hip), turn, 1e-4f);
        EXPECT_NEAR(hip.Toward.Dot(hip.Axis), 0.0f, 1e-5f);
        EXPECT_NEAR(hip.Toward.Magnitude(), 1.0f, 1e-5f);
    }
}

TEST(AnatomyProblems, APartThatHangsFromNothingIsNamedUnlessItIsTheBody)
{
    AnatomyData body = KneeHeldTo(90.0f);
    body.Parts.push_back({ .Name = "foot_l", .Bone = "foot_l", .Joint = {}, .Shapes = body.Parts[0].Shapes });
    const std::vector<AnatomyProblem> loose = ProblemsWith(body, {});
    ASSERT_EQ(loose.size(), 1u);
    EXPECT_EQ(loose.front().Text, "The left foot hangs from nothing.");
    body.Parts.back().Shapes.clear();
    EXPECT_EQ(ProblemsWith(body, {}).front().Text, "The left foot has no shape for a shot to strike.");
}
