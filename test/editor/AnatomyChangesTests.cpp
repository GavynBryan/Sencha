// A body's parts changed as values: guesses kept and refitted, a part changed by hand left alone, one side made like
// the other, and parts hung from each other without ever a ring.

#include "PlainBody.h"

#include "authoring/AnatomyBends.h"
#include "authoring/AnatomyChanges.h"
#include "authoring/AnatomyFit.h"
#include "authoring/AnatomyMirror.h"
#include "authoring/AnatomyNames.h"
#include "authoring/AnatomyRoom.h"

#include <math/Angle.h>
#include <math/geometry/3d/UnitOr.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <numeric>
#include <string>
#include <vector>

namespace
{
const SkeletonData kSkeleton = PlainBody::Skeleton();
const std::vector<Transform3f> kBound = BoundJoints(kSkeleton);

AnatomyFit FitTo(float smallest)
{
    const BoundFlesh flesh = FleshOf(PlainBody::Mesh());
    AnatomyFit fit = FitAnatomy(flesh, kSkeleton, { .SmallestPart = smallest });
    NameGuesses(fit, PartNamesOf(fit, fit, flesh, kSkeleton, kBound));
    return fit;
}

AnatomyData AllKept(const AnatomyFit& fit)
{
    std::vector<std::size_t> all(fit.Parts.size());
    std::iota(all.begin(), all.end(), std::size_t{ 0 });
    return WithGuessesKept({}, fit, kSkeleton, all);
}

AnatomyPart& Part(AnatomyData& body, std::string_view name)
{
    return body.Parts[*PartNamed(body, name)];
}

std::string HeldBy(const AnatomyData& body, std::string_view name)
{
    const std::int16_t held = body.Parts[*PartNamed(body, name)].HangsFrom;
    return held == kHangsFromNothing ? "" : body.Parts[static_cast<std::size_t>(held)].Name;
}

Vec3d InModel(const AnatomyPart& part)
{
    return kBound[PlainBody::IndexOf(part.Bone)].TransformPoint(part.Shapes.front().Shape.Center);
}
} // namespace

TEST(AnatomyChanges, AGuessHangsFromTheNearestOneKeptAboveItWhateverOrderTheyAreKeptIn)
{
    const AnatomyFit fit = FitTo(0.17f);
    const std::size_t shin = *fit.PartOn(PlainBody::IndexOf("shin_l"));
    const std::size_t pelvis = *fit.PartOn(PlainBody::IndexOf("pelvis"));
    const std::size_t thigh = *fit.PartOn(PlainBody::IndexOf("thigh_l"));

    AnatomyData body = WithGuessesKept({}, fit, kSkeleton, std::array{ shin });
    ASSERT_EQ(body.Parts.size(), 1u) << "one alone is a body";
    EXPECT_EQ(HeldBy(body, "shin_l"), "");
    body = WithGuessesKept(std::move(body), fit, kSkeleton, std::array{ pelvis });
    EXPECT_EQ(HeldBy(body, "shin_l"), "pelvis");
    body = WithGuessesKept(std::move(body), fit, kSkeleton, std::array{ thigh });
    EXPECT_EQ(HeldBy(body, "thigh_l"), "pelvis");
}

TEST(AnatomyChanges, APartChangedByHandSurvivesEveryDivisionAndTheRestFollow)
{
    const std::vector<AnatomyFit> fits{ FitTo(0.3f), FitTo(0.17f), FitTo(0.02f) };
    AnatomyData body = AllKept(fits[2]);
    ASSERT_TRUE(PartNamed(body, "finger_l"));
    Part(body, "finger_l").Shapes.front().Shape.Radius += 0.01f;
    const AnatomyPart shaped = Part(body, "finger_l");

    std::vector<bool> follows;
    for (std::size_t part = 0; part < body.Parts.size(); ++part)
        follows.push_back(IsAsGuessed(body, part, kSkeleton, fits));
    EXPECT_EQ(std::ranges::count(follows, false), 1);

    const AnatomyData coarser = Refitted(body, fits[1], kSkeleton, follows);
    EXPECT_FALSE(PartNamed(coarser, "finger_r")) << "a part nobody touched goes with the guess it came from";
    ASSERT_TRUE(PartNamed(coarser, "finger_l"));
    EXPECT_EQ(coarser.Parts[*PartNamed(coarser, "finger_l")].Shapes.front().Shape, shaped.Shapes.front().Shape);
    EXPECT_EQ(HeldBy(coarser, "finger_l"), "forearm_l");
}

TEST(AnatomyChanges, AnOvalNarrowedOrTurnedIsNoGuessAndHalfATurnOfItIsNoChange)
{
    std::vector<AnatomyFit> fits{ FitTo(0.17f) };
    AnatomyJoint& guess = fits[0].Parts[*fits[0].PartOn(PlainBody::IndexOf("forearm_l"))].Joint;
    guess = RoundCone(Vec3d::Up(), -0.1f, 0.1f, 0.8f);
    guess.SwingAcross = 0.3f;
    AnatomyData body = AllKept(fits[0]);
    const auto withJoint = [&](const AnatomyJoint& joint) {
        Part(body, "forearm_l").Joint = joint;
        return IsAsGuessed(body, *PartNamed(body, "forearm_l"), kSkeleton, fits);
    };
    EXPECT_TRUE(withJoint(guess));

    AnatomyJoint changed = guess;
    changed.SwingAcross = 0.2f;
    EXPECT_FALSE(withJoint(changed));
    changed = guess;
    changed.Toward = guess.Axis.Cross(guess.Toward);
    EXPECT_FALSE(withJoint(changed));
    changed.Toward = -guess.Toward;
    EXPECT_TRUE(withJoint(changed));
}

TEST(AnatomyChanges, OneSideIsMadeLikeTheOther)
{
    AnatomyData body = AllKept(FitTo(0.17f));
    AnatomyPart& left = Part(body, "forearm_l");
    left.Shapes.front().Shape.Radius = 0.09f;
    left.Shapes.front().Shape.Center.Y += 0.05f;
    left.Joint = { .Kind = AnatomyJointKind::Hinge, .Axis = Vec3d(0.0f, 0.0f, 1.0f), .MinTurn = 0.0f, .MaxTurn = 2.0f };

    body = WithOppositeAlike(std::move(body), kSkeleton, kBound, *PartNamed(body, "forearm_l"));
    const AnatomyPart& right = Part(body, "forearm_r");
    EXPECT_FLOAT_EQ(right.Shapes.front().Shape.Radius, 0.09f);
    const Vec3d across = InModel(Part(body, "forearm_l"));
    EXPECT_NEAR((InModel(right) - Vec3d(-across.X, across.Y, across.Z)).Magnitude(), 0.0f, 0.001f);

    // Bent as far as each may, the two hands are still each other's mirror image.
    const auto handOf = [&](const char* side) {
        const std::string bone = std::string("forearm") + side;
        const Transform3f& elbow = kBound[PlainBody::IndexOf(bone)];
        const AnatomyJoint& joint = Part(body, bone).Joint;
        const Quatf bent = elbow.Rotation * Quatf::FromAxisAngle(joint.Axis, joint.MaxTurn);
        return elbow.Position + bent.RotateVector(Vec3d(0.0f, 0.3f, 0.0f));
    };
    const Vec3d hand = handOf("_l");
    EXPECT_NEAR((handOf("_r") - Vec3d(-hand.X, hand.Y, hand.Z)).Magnitude(), 0.0f, 0.001f);
}

TEST(AnatomyChanges, AnOvalConeIsMirroredWithItsPart)
{
    AnatomyData body = AllKept(FitTo(0.17f));
    AnatomyJoint oval = RoundCone(UnitOr({ 0.3f, 1.0f, 0.2f }, Vec3d::Up()), -0.2f, 0.4f, 1.0f);
    oval.SwingAcross = 0.4f;
    SetOvalTurn(oval, 0.7f);
    Part(body, "upper_arm_l").Joint = oval;
    body = WithOppositeAlike(std::move(body), kSkeleton, kBound, *PartNamed(body, "upper_arm_l"));
    const AnatomyJoint& other = Part(body, "upper_arm_r").Joint;
    EXPECT_EQ(other.Swing, oval.Swing);
    EXPECT_EQ(other.SwingAcross, oval.SwingAcross);

    // Leant as far as each may toward one side of the oval, the two arms are each other's mirror image.
    const auto leansTo = [&](const char* bone, const AnatomyJoint& joint, float round) {
        const AxisLean lean = LeanOnRim(SwingLimitOf(joint), round);
        return kBound[PlainBody::IndexOf(bone)].Rotation.RotateVector(Leant(joint.Axis, joint.Toward, lean));
    };
    for (const float round : { 0.0f, 0.9f, 2.0f })
    {
        const Vec3d left = leansTo("upper_arm_l", oval, round);
        const Vec3d right = leansTo("upper_arm_r", other, -round);
        EXPECT_LT((right - Vec3d(-left.X, left.Y, left.Z)).Magnitude(), 1e-4f) << round;
    }
    EXPECT_TRUE(TurnsAlike(MirroredJoint(other, kBound[PlainBody::IndexOf("upper_arm_r")],
                                         kBound[PlainBody::IndexOf("upper_arm_l")]), oval));
    AnatomyJoint turned = oval;
    SetOvalTurn(turned, 1.2f);
    EXPECT_FALSE(TurnsAlike(turned, oval)) << "wide another way, so no width of the one is a width of the other";
}

TEST(AnatomyChanges, APartInTheMiddleHasNothingAcrossFromIt)
{
    const AnatomyData body = AllKept(FitTo(0.17f));
    EXPECT_FALSE(OppositePart(body, kSkeleton, kBound, *PartNamed(body, "chest")));
    EXPECT_EQ(OppositePart(body, kSkeleton, kBound, *PartNamed(body, "foot_r")), PartNamed(body, "foot_l"));
}

TEST(AnatomyChanges, NothingHangsFromItselfOrFromWhatItHolds)
{
    AnatomyData body = AllKept(FitTo(0.17f));
    const std::size_t thigh = *PartNamed(body, "thigh_l");
    const std::size_t foot = *PartNamed(body, "foot_l");
    ASSERT_TRUE(HangsUnder(body, foot, thigh));
    body = WithPartHung(std::move(body), thigh, foot, {});
    EXPECT_EQ(HeldBy(body, "thigh_l"), "pelvis");
    body = WithPartHung(std::move(body), thigh, thigh, {});
    EXPECT_EQ(HeldBy(body, "thigh_l"), "pelvis");
    body = WithPartHung(std::move(body), foot, thigh, {});
    EXPECT_EQ(HeldBy(body, "foot_l"), "thigh_l");
}

TEST(AnatomyChanges, WhatHungFromAPartThatIsRemovedHangsFromWhatItHungFrom)
{
    AnatomyData body = AllKept(FitTo(0.17f));
    const std::size_t parts = body.Parts.size();
    body = WithoutPart(std::move(body), *PartNamed(body, "shin_l"));
    EXPECT_EQ(body.Parts.size(), parts - 1);
    EXPECT_EQ(HeldBy(body, "foot_l"), "thigh_l");
    EXPECT_EQ(HeldBy(body, "foot_r"), "shin_r");
}

TEST(AnatomyChanges, APartRemovedFromARingLeavesNothingHangingFromWhatIsNotThere)
{
    const auto ringOf = [](std::int16_t parts) {
        AnatomyData ring;
        for (std::int16_t part = 0; part < parts; ++part)
            ring.Parts.push_back({ .Name = std::string(1, static_cast<char>('a' + part)), .Bone = "b",
                                   .HangsFrom = static_cast<std::int16_t>((part + 1) % parts), .Joint = {},
                                   .Shapes = { {} } });
        ring.Parts.push_back({ .Name = "held", .Bone = "b", .HangsFrom = 0, .Joint = {}, .Shapes = { {} } });
        return ring;
    };
    for (const std::int16_t parts : { 1, 2, 3 })
        for (std::size_t part = 0; part < static_cast<std::size_t>(parts); ++part)
        {
            SCOPED_TRACE(std::to_string(parts) + " round, without " + std::to_string(part));
            const AnatomyData without = WithoutPart(ringOf(parts), part);
            for (const AnatomyPart& left : without.Parts)
                EXPECT_LT(left.HangsFrom, static_cast<std::int16_t>(without.Parts.size()));
            EXPECT_EQ(LooseParts(without).size(), 1u) << "and the ring is broken";
        }
}

TEST(AnatomyChanges, GuessesThatShareNothingAreKeptWithThoseUpToWhereTheyMeet)
{
    const AnatomyFit fit = FitTo(0.17f);
    const auto on = [&](const char* bone) { return *fit.PartOn(PlainBody::IndexOf(bone)); };
    const AnatomyData legs = WithGuessesKept({}, fit, kSkeleton, std::array{ on("shin_l"), on("shin_r") });
    std::vector<std::string> names;
    for (const AnatomyPart& part : legs.Parts)
        names.push_back(part.Name);
    std::ranges::sort(names);
    EXPECT_EQ(names, (std::vector<std::string>{ "pelvis", "shin_l", "shin_r", "thigh_l", "thigh_r" }));
    EXPECT_EQ(LooseParts(legs), (std::vector<std::size_t>{ *PartNamed(legs, "pelvis") }));

    const AnatomyData arms = WithGuessesKept({}, fit, kSkeleton, std::array{ on("forearm_l"), on("upper_arm_r") });
    EXPECT_TRUE(PartNamed(arms, "chest"));
    EXPECT_FALSE(PartNamed(arms, "pelvis")) << "they meet at the chest";
    EXPECT_EQ(LooseParts(arms).size(), 1u);
}

TEST(AnatomyRoom, ABodyHasRoomForThirtyTwoPartsAndSixtyFourShapesAndSaysWhichItLacks)
{
    AnatomyData body;
    while (body.Parts.size() < kMostAnatomyParts)
        body.Parts.push_back({ .Name = "p", .Bone = "x", .Joint = {}, .Shapes = { {} } });
    EXPECT_TRUE(FitsInABody(body));
    EXPECT_EQ(RoomForParts(body), 0u);
    EXPECT_EQ(WhyNoRoomForParts(body, 1), "A body has at most 32 parts, and this one has them all.");
    body.Parts.push_back({ .Name = "p", .Bone = "x", .Joint = {}, .Shapes = {} });
    EXPECT_FALSE(FitsInABody(body));

    body.Parts.assign(1, { .Name = "p", .Bone = "x", .Joint = {}, .Shapes = std::vector<AnatomyShape>(kMostBodyParts - 1) });
    EXPECT_EQ(RoomForParts(body), 1u);
    EXPECT_EQ(WhyNoRoomForParts(body, 3), "There is room for 1 more shape, and this takes 3.");
    EXPECT_EQ(WhyNoRoomForShapes(body, 2), "There is room for 1 more shape, and this takes 2.");
    body.Parts.front().Shapes.emplace_back();
    EXPECT_TRUE(FitsInABody(body));
    EXPECT_EQ(WhyNoRoomForParts(body, 1), "A body has at most 64 shapes, and this one has them all.");
    body.Parts.front().Shapes.emplace_back();
    EXPECT_FALSE(FitsInABody(body));
}
