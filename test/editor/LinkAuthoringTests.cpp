// The pure kernels link authoring shares: where an aperture stands in an
// opening, how two ends follow an edge edit, how a link turns end for end, and
// what state a link and an aperture read as.

#include <gtest/gtest.h>

#include "document/LinkAuthoring.h"
#include "document/WorldDocument.h"

#include <math/geometry/3d/ApertureFrame.h>

#include <vector>

namespace
{
constexpr float kNear = 1.0e-4f;

Transform3f Facing(Vec3d at, float yawRadians)
{
    Transform3f frame = Transform3f::Identity();
    frame.Position = at;
    frame.Rotation = Quatf::FromAxisAngle(Vec3d::Up(), yawRadians);
    return frame;
}

ContentRiskRecord Record(LinkId link, ContentRiskSeverity severity, std::string rule)
{
    return { .Severity = severity, .Kind = ContentRiskSourceKind::Link, .SourceId = link.Value, .RuleId = std::move(rule), .Message = {} };
}
} // namespace

TEST(LinkAuthoring, AnApertureStandsOnTheSillFacingIntoTheOpeningsSpace)
{
    Transform3f opening = Facing({ 4, 1, 2 }, 0.5f);
    opening.Scale = Vec3d(2.0f, 2.0f, 2.0f);
    const ApertureFit fit = FitApertureToOpening(opening, { 0.5f, 1.1f });
    EXPECT_NEAR((fit.Frame.Position - (opening.Position + opening.Up() * 1.1f)).Magnitude(), 0.0f, kNear);
    EXPECT_NEAR(fit.Frame.Forward().Dot(opening.Rotation.RotateVector(Vec3d{ 0, 0, -1 })), 1.0f, kNear)
        << "the opening's +Z leaves its space, so the aperture's front faces back in";
    EXPECT_EQ(fit.Frame.Scale, Vec3d(1.0f, 1.0f, 1.0f)) << "an aperture has unit scale";
    EXPECT_EQ(CheckApertureFrame(fit.Frame, fit.HalfExtents), ApertureFrameFault::None);
}

TEST(LinkAuthoring, BothEndsTakeTheSmallerOpening)
{
    const std::array<ApertureFit, 2> fits =
        FitLinkToOpenings({ Facing({ 0, 0, 0 }, 0.0f), 1.0f, 2.4f }, { Facing({ 9, 3, 0 }, 1.0f), 1.6f, 2.0f });
    EXPECT_EQ(fits[0].HalfExtents, (Vec2d{ 0.5f, 1.0f }));
    EXPECT_EQ(fits[1].HalfExtents, (Vec2d{ 0.5f, 1.0f }));
    EXPECT_NEAR(fits[0].Frame.Position.Y, 1.0f, kNear);
    EXPECT_NEAR(fits[1].Frame.Position.Y, 4.0f, kNear);
}

TEST(LinkAuthoring, AnEdgeEditMovesThePartnerSoTheMappingHolds)
{
    Transform3f a = Facing({ -5, 1, 0 }, 0.3f);
    Transform3f b = Facing({ 7, 2, 4 }, 2.1f);
    const Transform3f before = ApertureMapping(MakeApertureFrame(a, { 1, 1 }), MakeApertureFrame(b, { 1, 1 }));
    ShiftLinkedApertures(a, b, { 0.4f, -0.25f });
    const Transform3f after = ApertureMapping(MakeApertureFrame(a, { 1.4f, 0.75f }), MakeApertureFrame(b, { 1.4f, 0.75f }));
    for (const Vec3d point : { Vec3d{ -5, 1, 0 }, Vec3d{ -4, 0, 1 }, Vec3d{ 3, 8, -2 } })
        EXPECT_NEAR((before.TransformPoint(point) - after.TransformPoint(point)).Magnitude(), 0.0f, 1.0e-3f);
}

TEST(LinkAuthoring, SwappingEndsTurnsReferencesZonesAndDirections)
{
    WorldLink link;
    link.ZoneA = ZoneId{ 1 };
    link.ZoneB = ZoneId{ 2 };
    link.EndpointA.Target = PersistentEntityId{ 10 };
    link.EndpointB.Target = PersistentEntityId{ 20 };
    link.Directions = DockDirectionAToB;
    SwapWorldLinkEnds(link);
    EXPECT_EQ(link.ZoneA, ZoneId{ 2 });
    EXPECT_EQ(link.ZoneB, ZoneId{ 1 });
    EXPECT_EQ(link.EndpointA.Target, PersistentEntityId{ 20 });
    EXPECT_EQ(link.EndpointB.Target, PersistentEntityId{ 10 });
    EXPECT_EQ(link.Directions, DockDirectionBToA);
    link.Directions = DockDirectionBoth;
    SwapWorldLinkEnds(link);
    EXPECT_EQ(link.Directions, DockDirectionBoth);
}

TEST(LinkAuthoring, StatesReadFromTheValidationRecords)
{
    WorldLink link;
    link.Id = LinkId{ 7 };
    EXPECT_EQ(StateOfLink(link, {}), LinkState::DemandOnly);
    link.EndpointA.Target = PersistentEntityId{ 10 };
    link.EndpointB.Target = PersistentEntityId{ 20 };
    EXPECT_EQ(StateOfLink(link, {}), LinkState::Linked);
    const std::vector<ContentRiskRecord> tipped{ Record(link.Id, ContentRiskSeverity::Warning, "partition.link.not_upright") };
    EXPECT_EQ(StateOfLink(link, tipped), LinkState::NotUpright);
    const std::vector<ContentRiskRecord> broken{ Record(link.Id, ContentRiskSeverity::Error, "partition.link.extents_differ"),
                                                 Record(LinkId{ 8 }, ContentRiskSeverity::Warning, "other") };
    EXPECT_EQ(StateOfLink(link, broken), LinkState::Invalid);

    EXPECT_EQ(StateOfAperture({}, {}), ApertureState::Unlinked);
    const std::vector<ApertureClaim> one{ { .Link = PersistentEntityId{ 1 }, .Value = link, .IsEndB = false } };
    EXPECT_EQ(StateOfAperture(one, tipped), ApertureState::NotUpright);
    const std::vector<ApertureClaim> two{ one.front(), one.front() };
    EXPECT_EQ(StateOfAperture(two, {}), ApertureState::Invalid) << "two links naming one aperture";
}
