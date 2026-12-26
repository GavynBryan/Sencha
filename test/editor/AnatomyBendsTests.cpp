// What clips make of a joint: the fan or cone it is guessed as, how far they use it, and how far past its limit.

#include "PlainBody.h"

#include "authoring/AnatomyBends.h"
#include "authoring/AnatomyFit.h"
#include "authoring/AnatomyProblems.h"

#include <math/Angle.h>

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace
{
const Vec3d kPin(1.0f, 0.0f, 0.0f);

PosedMoments Moments(const std::vector<AnimationClipData>& clips)
{
    std::vector<NamedClip> played;
    for (const AnimationClipData& clip : clips)
        played.push_back({ .Name = "clip " + std::to_string(played.size() + 1), .Clip = &clip });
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
    AnatomyData body;
    body.Parts.push_back({ .Name = "thigh_l", .Bone = "thigh_l", .Joint = {}, .Shapes = { {} } });
    body.Parts.push_back({ .Name = "shin_l", .Bone = "shin_l", .HangsFrom = 0,
                           .Joint = { .Kind = AnatomyJointKind::Hinge, .Axis = kPin, .MinTurn = 0.0f,
                                      .MaxTurn = ToRadians(degrees) },
                           .Shapes = { {} } });
    return body;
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
}

TEST(AnatomyBends, AJointNothingTurnsIsAModestCone)
{
    const AnatomyJoint still = GuessedJoint(Vec3d::Up(), {});
    EXPECT_EQ(still.Kind, AnatomyJointKind::Cone);
    EXPECT_GT(still.Swing, 0.0f);
    EXPECT_LT(still.Swing, ToRadians(60.0f));
}

TEST(AnatomyBends, ALimbHeldByAnotherTurnsAgainstItAndNotTheModel)
{
    const std::vector<AnimationClipData> clips{ PlainBody::Bending("thigh_l", kPin, 1.0f) };
    const UsedBend used = BendAbout(kPin, ShinTurns(clips));
    EXPECT_NEAR(used.Most, 0.0f, 0.001f);
    EXPECT_NEAR(used.Lean, 0.0f, 0.002f);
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
}

TEST(AnatomyProblems, AWidenedJointAllowsAllThatIsUsedOfItAndNamesEachLimitItMoved)
{
    AnatomyJoint knee{ .Kind = AnatomyJointKind::Hinge, .Axis = kPin, .MinTurn = 0.0f, .MaxTurn = ToRadians(40.0f) };
    const UsedBend on{ .Least = 0.0f, .Most = ToRadians(61.3f) };
    EXPECT_EQ(WideningTexts(knee, WidenedTo(knee, on)), (std::vector<std::string>{ "40° → 62°" }));
    EXPECT_EQ(PastLimitOf(WidenedTo(knee, on), on).By, 0.0f);
    EXPECT_EQ(WidenedTo(knee, on).MinTurn, 0.0f);

    const UsedBend both{ .Least = ToRadians(-10.0f), .Most = ToRadians(61.3f) };
    EXPECT_EQ(WideningTexts(knee, WidenedTo(knee, both)),
              (std::vector<std::string>{ "bends 40° → 62°", "bends back 0° → 10°" }));
    const UsedBend inside{ .Least = 0.0f, .Most = ToRadians(30.0f) };
    EXPECT_TRUE(WideningTexts(knee, WidenedTo(knee, inside)).empty());
}

TEST(AnatomyProblems, APartThatHangsFromNothingIsNamedUnlessItIsTheBody)
{
    AnatomyData body = KneeHeldTo(90.0f);
    body.Parts.push_back({ .Name = "foot_l", .Bone = "foot_l", .Joint = {}, .Shapes = { {} } });
    const std::vector<AnatomyProblem> loose = ProblemsWith(body, {});
    ASSERT_EQ(loose.size(), 1u);
    EXPECT_EQ(loose.front().Text, "The left foot hangs from nothing.");
    body.Parts.back().Shapes.clear();
    EXPECT_EQ(ProblemsWith(body, {}).front().Text,
              "The left foot has no shape. Delete it, and click there to add it again.");
}
