// The carried doorway world (templates/fps/assets/carried_doorway.sworld) as authored.

#include "AuthoredLinkWorld.h"

#include "document/LinkArrival.h"

#include <world/GravityFrame.h>

#include <gtest/gtest.h>

#include <cmath>
#include <span>

using namespace AuthoredLinkWorldTest;

TEST(CarriedDoorwayWorld, ItsLinksValidateAndLeadOntoTheEastWallAndBackToTheFloor)
{
    const AuthoredLinkWorld world("carried_doorway");
    ASSERT_EQ(world.Links.size(), 2u);
    ASSERT_EQ(world.Apertures.size(), 4u);
    world.ExpectLinksValidate();

    LinkCrossingTest::LinkCrossingHost host;
    world.StandUpIn(host);
    const std::span<const ResolvedLink> links = host.Runtime.Entities().GetResource<ResolvedLinks>().Active();
    ASSERT_EQ(links.size(), 2u);
    const bool firstLeavesTheFloor = std::abs(links[0].FrameA.Normal.Y) < 0.5f;
    const ResolvedLink& ontoTheWall = links[firstLeavesTheFloor ? 0 : 1];
    const ResolvedLink& back = links[firstLeavesTheFloor ? 1 : 0];
    for (const ResolvedLink& link : links)
    {
        EXPECT_EQ(link.Gravity, LinkGravity::Carried);
        EXPECT_EQ(link.Directions, static_cast<std::uint32_t>(DockDirectionAToB));
    }
    const GravityFrame onTheWall = CarriedGravityFrame({}, ontoTheWall.AToB.Rotation);
    EXPECT_EQ(UpOf(onTheWall), Vec3d(-1.0f, 0.0f, 0.0f)) << "off the east wall";
    EXPECT_TRUE(SameFrameBytes(CarriedGravityFrame(onTheWall, back.AToB.Rotation), GravityFrame{}));
}

TEST(CarriedDoorwayWorld, KyusuShowsTheRedDoorsArrivalsOnTheBlueWallAndTheYellowOnesBackOnTheFloor)
{
    const AuthoredLinkWorld world("carried_doorway");
    ASSERT_EQ(world.Links.size(), 2u);
    for (const AuthoredLinkCookInput& authored : world.Links)
    {
        const ApertureFrame a = *AuthoredApertureFrame(world.Apertures, authored.Link.EndpointA.Target);
        const ApertureFrame b = *AuthoredApertureFrame(world.Apertures, authored.Link.EndpointB.Target);
        const std::optional<ExpectedArrival> arrival =
            ExpectedArrivalAt(authored.Link, { a, b }, DockSide::B, kDefaultCharacter);
        ASSERT_TRUE(arrival.has_value());
        const bool throughTheRedDoor = std::abs(a.Normal.Y) < 0.5f;
        const Vec3d up = throughTheRedDoor ? Vec3d(-1.0f, 0.0f, 0.0f) : Vec3d::Up();
        EXPECT_NEAR(arrival->Pose.Up().Dot(up), 1.0f, 1.0e-6f);
        EXPECT_EQ(arrival->Ground, throughTheRedDoor ? StandsOn::Wall : StandsOn::Floor);
        const Vec3d walkingOn = throughTheRedDoor ? Vec3d::Up() : b.Normal;
        EXPECT_NEAR(arrival->Pose.Forward().Dot(walkingOn), 1.0f, 1.0e-4f) << "up the wall, or out of the doorway";
        EXPECT_FALSE(ExpectedArrivalAt(authored.Link, { a, b }, DockSide::A, kDefaultCharacter).has_value());
    }
}
