// Queries that continue through a world link for one hop: the ray or sweep up to
// the aperture, then on from the other aperture with the length left, reporting
// the link it came through.

#include "../support/LinkedZonesFixture.h"

#include <authored/AuthoredApi.h>
#include <authored/AuthoredQueryDispatcher.h>
#include <logic/PhysicsAuthoredQueries.h>
#include <physics/LinkedPhysicsQueries.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>

#include <gtest/gtest.h>

#include <vector>

using namespace linked_zones;

namespace
{
    constexpr LinkId kDoor{ 0xe1 };
    const EntityId kWall{ 31, 1 };
    const EntityId kFarTarget{ 32, 1 };
    const EntityId kNearTarget{ 33, 1 };

    void Box(PhysicsWorld& physics, EntityId entity, const Vec3d& centre, const Vec3d& half)
    {
        BodyDesc box;
        box.Shape = CollisionShape::MakeBox(half);
        box.Position = centre;
        box.Motion = BodyMotion::Static;
        box.Layer = CollisionLayer::Static;
        box.UserData = PackEntity(entity);
        (void)physics.AddBody(box);
    }

    // The room's aperture stands at the origin facing -Z, its wall 2.5 m behind it;
    // the hall's stands at x = 40 facing -X, with a target 4.5 m in front of it.
    struct LinkedRange
    {
        LinkedRange()
        {
            Box(Physics, kWall, Vec3d(0.0f, 1.0f, 3.0f), Vec3d(10.0f, 3.0f, 0.5f));
            Box(Physics, kFarTarget, Vec3d(35.0f, 1.0f, 0.0f), Vec3d(0.5f, 3.0f, 3.0f));
            Links.push_back(MakeResolvedLink(kDoor, At(Vec3d(0.0f, 1.0f, 0.0f)), At(Vec3d(40.0f, 1.0f, 0.0f), 90.0f)));
        }

        PhysicsWorld Physics;
        std::vector<ResolvedLink> Links;
    };

    const PhysicsQueryFilter kEverything{};
}

TEST(LinkedPhysicsQueries, ARayThroughAnApertureStrikesWhatIsInFrontOfTheOther)
{
    LinkedRange range;
    const LinkedRaycastHit traced = RaycastThroughLinks(PhysicsQueries(range.Physics), range.Links, nullptr,
                                                        Vec3d(0.0f, 1.0f, -5.0f), Vec3d(0.0f, 0.0f, 1.0f), 20.0f,
                                                        kEverything);
    ASSERT_TRUE(traced.Hit.Hit);
    EXPECT_EQ(traced.Hit.Entity, kFarTarget) << "not the wall behind the aperture it entered";
    EXPECT_NEAR(traced.Hit.Point.X, 35.5f, 1e-3f);
    EXPECT_NEAR(traced.Hit.Normal.X, 1.0f, 1e-3f) << "the normal is in the space it struck in";
    EXPECT_NEAR(traced.Hit.Distance, 5.0f + 4.5f, 1e-3f) << "the distance counts both sides";
}

// What `entry` lets a query enter: a link whose far zone is drawn and not played in is one an eye or
// a particle crosses and a traveller does not, and a link the far zone plays in without being drawn the reverse.
TEST(LinkedPhysicsQueries, ARayEntersTheAperturesItsEntryLetsIt)
{
    const Vec3d from(0.0f, 1.0f, -5.0f);
    const Vec3d ahead(0.0f, 0.0f, 1.0f);
    {
        LinkedRange range;
        range.Links[0].ParticipationB = { .Visible = true };
        const PhysicsQueries queries(range.Physics);
        const LinkedRaycastHit travel = RaycastThroughLinks(queries, range.Links, nullptr, from, ahead, 20.0f, kEverything);
        EXPECT_FALSE(travel.Through.has_value()) << "a traveller does not meet a door that does not open to physics";
        EXPECT_EQ(travel.Hit.Entity, kWall);
        const LinkedRaycastHit shown =
            RaycastThroughLinks(queries, range.Links, nullptr, from, ahead, 20.0f, kEverything, LinkEntry::Shown);
        ASSERT_TRUE(shown.Through.has_value());
        EXPECT_EQ(shown.Hit.Entity, kFarTarget);
    }
    {
        LinkedRange range;
        range.Links[0].ParticipationB = { .Physics = true };
        const PhysicsQueries queries(range.Physics);
        const LinkedRaycastHit travel = RaycastThroughLinks(queries, range.Links, nullptr, from, ahead, 20.0f, kEverything);
        EXPECT_TRUE(travel.Through.has_value());
        const LinkedRaycastHit shown =
            RaycastThroughLinks(queries, range.Links, nullptr, from, ahead, 20.0f, kEverything, LinkEntry::Shown);
        EXPECT_FALSE(shown.Through.has_value()) << "a link its far zone does not draw is not entered by what is only seen";
        EXPECT_EQ(shown.Hit.Entity, kWall);
    }
}

TEST(LinkedPhysicsQueries, ARayBesideTheApertureStrikesTheWall)
{
    LinkedRange range;
    const LinkedRaycastHit traced = RaycastThroughLinks(PhysicsQueries(range.Physics), range.Links, nullptr,
                                                        Vec3d(3.0f, 1.0f, -5.0f), Vec3d(0.0f, 0.0f, 1.0f), 20.0f,
                                                        kEverything);
    ASSERT_TRUE(traced.Hit.Hit);
    EXPECT_EQ(traced.Hit.Entity, kWall);
    EXPECT_FALSE(traced.Through.has_value());
}

TEST(LinkedPhysicsQueries, AHitThroughALinkNamesTheLinkAndTheSideItEntered)
{
    LinkedRange range;
    range.Links[0].Link = EntityId{ 90, 1 };
    const LinkedRaycastHit traced = RaycastThroughLinks(PhysicsQueries(range.Physics), range.Links, nullptr,
                                                        Vec3d(0.0f, 1.0f, -5.0f), Vec3d(0.0f, 0.0f, 1.0f), 20.0f,
                                                        kEverything);
    ASSERT_TRUE(traced.Through.has_value());
    EXPECT_EQ(traced.Through->Id, kDoor);
    EXPECT_EQ(traced.Through->Link, (EntityId{ 90, 1 }));
    EXPECT_EQ(traced.Through->Entered, DockSide::A);
    EXPECT_NEAR(traced.Through->Distance, 5.0f, 1e-3f);
    EXPECT_NEAR(traced.Through->ExitDirection.X, -1.0f, 1e-4f);
    const Vec3d back = InverseRigidMapping(traced.Through->Mapping).Rotation.RotateVector(traced.Through->ExitDirection);
    EXPECT_NEAR(back.Z, 1.0f, 1e-4f) << "the mapping carries a direction back to where it was aimed";
}

TEST(LinkedPhysicsQueries, SomethingBeforeTheApertureIsStruckThere)
{
    LinkedRange range;
    Box(range.Physics, kNearTarget, Vec3d(0.0f, 1.0f, -2.0f), Vec3d(0.5f, 0.5f, 0.5f));
    const LinkedRaycastHit traced = RaycastThroughLinks(PhysicsQueries(range.Physics), range.Links, nullptr,
                                                        Vec3d(0.0f, 1.0f, -5.0f), Vec3d(0.0f, 0.0f, 1.0f), 20.0f,
                                                        kEverything);
    ASSERT_TRUE(traced.Hit.Hit);
    EXPECT_EQ(traced.Hit.Entity, kNearTarget);
    EXPECT_FALSE(traced.Through.has_value());
}

TEST(LinkedPhysicsQueries, AMissThroughALinkStillSaysWhereItWent)
{
    LinkedRange range;
    const LinkedRaycastHit traced = RaycastThroughLinks(PhysicsQueries(range.Physics), range.Links, nullptr,
                                                        Vec3d(0.0f, 1.0f, -5.0f), Vec3d(0.0f, 0.0f, 1.0f), 8.0f,
                                                        kEverything);
    EXPECT_FALSE(traced.Hit.Hit) << "the far target is past the length left";
    ASSERT_TRUE(traced.Through.has_value());
    EXPECT_NEAR(traced.Through->Exit.X, 40.0f, 1e-3f);
}

TEST(LinkedPhysicsQueries, AOneWayLinkIsNotEnteredFromItsExit)
{
    LinkedRange range;
    range.Links[0].Directions = DockDirectionBToA;
    const LinkedRaycastHit traced = RaycastThroughLinks(PhysicsQueries(range.Physics), range.Links, nullptr,
                                                        Vec3d(0.0f, 1.0f, -5.0f), Vec3d(0.0f, 0.0f, 1.0f), 20.0f,
                                                        kEverything);
    ASSERT_TRUE(traced.Hit.Hit);
    EXPECT_EQ(traced.Hit.Entity, kWall);
    EXPECT_FALSE(traced.Through.has_value());
}

TEST(LinkedPhysicsQueries, ARayDoesNotContinueIntoAZoneOutsideThePhysicsSet)
{
    LinkedRange range;
    range.Links[0].ParticipationB = ZoneParticipation{ .Visible = true, .Logic = true };
    const LinkedRaycastHit traced = RaycastThroughLinks(PhysicsQueries(range.Physics), range.Links, nullptr,
                                                        Vec3d(0.0f, 1.0f, -5.0f), Vec3d(0.0f, 0.0f, 1.0f), 20.0f,
                                                        kEverything);
    ASSERT_TRUE(traced.Hit.Hit);
    EXPECT_EQ(traced.Hit.Entity, kWall) << "nothing over there would meet it";
    EXPECT_FALSE(traced.Through.has_value());
}

TEST(LinkedPhysicsQueries, ASweptShapeCrossesByItsCentreAndKeepsItsFraction)
{
    LinkedRange range;
    const LinkedSweepHit swept = SweepShapeThroughLinks(PhysicsQueries(range.Physics), range.Links, nullptr,
                                                        CollisionShape::MakeSphere(0.25f), Vec3d(0.0f, 1.0f, -5.0f),
                                                        Quatf::Identity(), Vec3d(0.0f, 0.0f, 1.0f), 20.0f,
                                                        kEverything);
    ASSERT_TRUE(swept.Hit.Hit);
    EXPECT_EQ(swept.Hit.Entity, kFarTarget);
    ASSERT_TRUE(swept.Through.has_value());
    EXPECT_NEAR(swept.Hit.Fraction * 20.0f, 5.0f + 4.25f, 0.02f);
}

TEST(LinkedPhysicsQueries, WithNoLinkItIsThePlainQuery)
{
    LinkedRange range;
    const PhysicsQueries queries(range.Physics);
    const LinkedRaycastHit traced = RaycastThroughLinks(queries, {}, nullptr, Vec3d(0.0f, 1.0f, -5.0f),
                                                        Vec3d(0.0f, 0.0f, 1.0f), 20.0f, kEverything);
    const RaycastHit plain = queries.Raycast(Vec3d(0.0f, 1.0f, -5.0f), Vec3d(0.0f, 0.0f, 1.0f), 20.0f, kEverything);
    EXPECT_EQ(traced.Hit.Entity, plain.Hit ? plain.Entity : EntityId{});
    EXPECT_FLOAT_EQ(traced.Hit.Distance, plain.Distance);
    EXPECT_FALSE(traced.Through.has_value());
}

// With no link in the way it answers as the plain query does, however short: a ray of no
// length that starts inside a box still meets it.
TEST(LinkedPhysicsQueries, ALengthOfZeroOrLessWithNoLinkInTheWayIsThePlainQuery)
{
    LinkedRange range;
    const PhysicsQueries queries(range.Physics);
    const Vec3d inside(35.0f, 1.0f, 0.0f);
    const Vec3d ahead(0.0f, 0.0f, 1.0f);
    const CollisionShape ball = CollisionShape::MakeSphere(0.25f);
    for (const float length : { 0.0f, -1.0f })
    {
        const RaycastHit plainRay = queries.Raycast(inside, ahead, length, kEverything);
        ASSERT_TRUE(plainRay.Hit) << "a ray starting inside a box, of length " << length;
        const LinkedRaycastHit ray =
            RaycastThroughLinks(queries, range.Links, nullptr, inside, ahead, length, kEverything);
        EXPECT_TRUE(ray.Hit.Hit) << length;
        EXPECT_EQ(ray.Hit.Entity, plainRay.Entity) << length;
        EXPECT_FLOAT_EQ(ray.Hit.Distance, plainRay.Distance) << length;
        EXPECT_FALSE(ray.Through.has_value());

        const ShapeSweepHit plainSweep =
            queries.SweepShape(ball, inside, Quatf::Identity(), ahead, length, kEverything);
        const LinkedSweepHit sweep = SweepShapeThroughLinks(queries, range.Links, nullptr, ball, inside,
                                                            Quatf::Identity(), ahead, length, kEverything);
        EXPECT_EQ(sweep.Hit.Hit, plainSweep.Hit) << length;
        EXPECT_EQ(sweep.Hit.Entity, plainSweep.Entity) << length;
        EXPECT_FLOAT_EQ(sweep.Hit.Fraction, plainSweep.Fraction) << length;
        EXPECT_FALSE(sweep.Through.has_value());
    }
}

namespace
{
    constexpr ZoneId kRoom{ 0x81 };
    constexpr ZoneId kHall{ 0x82 };
    constexpr PersistentEntityId kRoomAperture{ 0x10 };
    constexpr PersistentEntityId kHallAperture{ 0x20 };

    AuthoredValue Vector(const Vec3d& v)
    {
        AuthoredVectorValue vector;
        vector.Length = 3;
        vector.Components[0] = v.X;
        vector.Components[1] = v.Y;
        vector.Components[2] = v.Z;
        return AuthoredValue::Vector(vector);
    }

    // The authored queries over a running world's resolved links.
    struct AuthoredLinkedRange : LinkedRange
    {
        AuthoredLinkedRange()
        {
            Zones.Import(kRoom, ZoneWith({ { kRoomAperture, At(Vec3d(0.0f, 1.0f, 0.0f)) } }));
            Zones.Import(kHall, ZoneWith({ { kHallAperture, At(Vec3d(40.0f, 1.0f, 0.0f), 90.0f) } }));
            Zones.Author({ Link(kDoor, kRoom, kRoomAperture, kHall, kHallAperture) });
            Zones.Resolve();
            AuthoredQueryRegistrationScope scope(Registry, "engine");
            DeclareAuthoredApi<PhysicsQueryOperations>(nullptr, &scope);
            EXPECT_TRUE(scope.Commit());
            Bound = BindAuthoredApi(nullptr, &Dispatcher, Queries);
        }

        LinkedZones Zones;
        PhysicsQueryOperations Queries{ Physics, Zones.Entities() };
        AuthoredQueryRegistry Registry;
        AuthoredQueryDispatcher Dispatcher{ Registry };
        AuthoredApiBindings Bound;
    };
}

TEST(LinkedPhysicsQueries, TheAuthoredTraceAnswersThroughALinkAndNamesIt)
{
    AuthoredLinkedRange range;
    ASSERT_EQ(range.Zones.Links().Active().size(), 1u);
    const AuthoredValue arguments[] = { Vector(Vec3d(0.0f, 1.0f, -5.0f)), Vector(Vec3d(0.0f, 0.0f, 1.0f)),
                                        AuthoredValue::Float(20.0), {}, {}, AuthoredValue::Enum("all") };
    AuthoredValue result;
    ASSERT_EQ(range.Dispatcher.Evaluate(range.Registry.Resolve(AuthoredApiDefinition<PhysicsQueryOperations>::Name_Trace),
                                        arguments, result),
              AuthoredQueryStatus::Value);
    ASSERT_EQ(result.Children().size(), 7u);
    EntityId struck;
    EntityId link;
    ASSERT_TRUE(result.Children()[1].TryGetEntity(struck));
    ASSERT_TRUE(result.Children()[4].TryGetEntity(link));
    EXPECT_EQ(struck, kFarTarget);
    EXPECT_EQ(link, range.Zones.Links().Active()[0].Link);
}

TEST(LinkedPhysicsQueries, AHitThroughALinkNamesTheRegionStruck)
{
    constexpr GameplayTagId kKnee{ 21 };
    LinkedRange range;
    const BodyPart knee[] = { { .Shape = CollisionShape::MakeSphere(0.2f), .Region = kKnee } };
    ASSERT_TRUE(range.Physics
                    .AddBodyOfParts({ .Parts = knee, .Position = Vec3d(37.0f, 1.0f, 0.0f),
                                      .UserData = PackEntity(kNearTarget) })
                    .IsValid());
    const PhysicsQueries queries(range.Physics);
    const Vec3d from(0.0f, 1.0f, -5.0f);
    const Vec3d ahead(0.0f, 0.0f, 1.0f);
    const LinkedRaycastHit ray = RaycastThroughLinks(queries, range.Links, nullptr, from, ahead, 20.0f, kEverything);
    ASSERT_TRUE(ray.Through.has_value());
    EXPECT_EQ(ray.Hit.Entity, kNearTarget);
    EXPECT_EQ(ray.Hit.Region, kKnee);
    const LinkedSweepHit swept = SweepShapeThroughLinks(queries, range.Links, nullptr, CollisionShape::MakeSphere(0.1f),
                                                        from, Quatf::Identity(), ahead, 20.0f, kEverything);
    ASSERT_TRUE(swept.Through.has_value());
    EXPECT_EQ(swept.Hit.Entity, kNearTarget);
    EXPECT_EQ(swept.Hit.Region, kKnee);
}

TEST(LinkedPhysicsQueries, TheAuthoredClearPathDoesNotContinueThroughALink)
{
    AuthoredLinkedRange range;
    EXPECT_FALSE(range.Queries.ClearPath(Vec3d(0.0f, 1.0f, -5.0f), Vec3d(0.0f, 1.0f, 3.0f), 0.0f, 0.0f, std::nullopt))
        << "a line through a link never reaches its end; it meets the wall behind the aperture";
    EXPECT_TRUE(range.Queries.ClearPath(Vec3d(0.0f, 1.0f, -5.0f), Vec3d(0.0f, 1.0f, 2.0f), 0.0f, 0.0f, std::nullopt))
        << "short of that wall";
}
