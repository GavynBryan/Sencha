// What a character carries is held about its own up and falls its way (docs/gameplay/carrying.md, "Whose gravity").

#include "../support/AngleBetween.h"
#include "AuthoredVehicleScene.h"
#include "ClientScene.h"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

namespace
{
constexpr float kHalf = 0.25f;
constexpr int kSettle = 120;
const Quatf kOntoTheWall = TurnedByDegrees(0.0f, 0.0f, 90.0f);

// A carrier on a floor of its own, far from the World's, with a crate asleep on it that nobody has given a gravity. All
// of it is turned together, so what is said in the floor's axes is the same whichever way the floor faces.
template <typename Scene>
struct OnAFloorTurned : Scene
{
    OnAFloorTurned(const Quatf& turn, float mass)
        : Floor(Vec3d(0.0f, 300.0f, 0.0f), CanonicalGravityFrame(turn).value(), Vec3d::One())
    {
        (void)this->Solid(Floor * Scene::At(Vec3d(0.0f, -0.5f, 0.0f)), Vec3d(20.0f, 0.5f, 20.0f), std::nullopt);
        this->Carrier = this->CharacterStanding(Floor);
        this->Body = CrateAsleep(Vec3d(0.0f, kHalf + 0.01f, -1.6f), mass);
        this->Tick(2);
    }

    EntityId CrateAsleep(const Vec3d& onTheFloor, float mass)
    {
        const EntityId crate =
            this->Solid(Floor * Scene::At(onTheFloor), Vec3d(kHalf, kHalf, kHalf), BodyMotion::Dynamic);
        RigidBody& body = *this->Entities().template TryGet<RigidBody>(crate);
        body.Mass = mass;
        body.Asleep = true;
        return crate;
    }

    Transform3f SeenFromTheFloor(EntityId body)
    {
        const BodyTransform pose = this->PoseOf(body);
        const Quatf back = Floor.Rotation.Conjugate();
        return { back.RotateVector(pose.Position - Floor.Position), back * pose.Rotation, Vec3d::One() };
    }
    Vec3d UpOfBody() { return UpOf(this->Reader(), this->Body); }
    Vec3d UpOfCarrier() { return UpOf(this->Reader(), this->Carrier); }

    Transform3f Floor;
};

struct Moment
{
    std::string Name;
    Transform3f Crate;
};

// Everything a carrier does with a crate, and where the crate was after each, in the axes of the floor.
std::vector<Moment> WhatIsDoneWithACrate(const Quatf& turn, float mass)
{
    OnAFloorTurned<CarryScene> scene(turn, mass);
    std::vector<Moment> moments;
    const auto after = [&](int ticks, const char* what) {
        scene.Tick(ticks);
        moments.push_back({ what, scene.SeenFromTheFloor(scene.Body) });
    };
    float yaw = 0.0f;
    float pitch = 0.0f;
    // At a rate that the heavier crate can follow.
    const auto lookRound = [&](float toYaw, float toPitch, int ticks) {
        const float byYaw = (toYaw - yaw) / static_cast<float>(ticks);
        const float byPitch = (toPitch - pitch) / static_cast<float>(ticks);
        for (int tick = 0; tick < ticks; ++tick)
        {
            scene.Look(scene.Carrier, yaw += byYaw, pitch += byPitch);
            scene.Tick();
        }
    };
    EXPECT_TRUE(scene.Take(scene.Carrier, scene.Body).Accepted());
    after(5, "on its way up");
    after(kSettle, "picked up");
    EXPECT_TRUE(scene.Drop(scene.Carrier).Accepted());
    after(kSettle, "put down");
    EXPECT_TRUE(scene.Take(scene.Carrier, scene.Body).Accepted());
    scene.Tick(kSettle);
    lookRound(1.0f, 0.0f, 40);
    after(0, "on its way round");
    lookRound(2.0f, 0.0f, 40);
    after(kSettle, "looked round");
    lookRound(2.0f, ToRadians(85.0f), 60);
    after(kSettle, "looked up as far as it follows");
    lookRound(2.0f, ToRadians(-60.0f), 90);
    after(kSettle, "looked down as far as it follows");
    lookRound(2.0f, 0.3f, 60);
    scene.Tick(kSettle);
    scene.Entities().TryGet<AimOrigin>(scene.Carrier)->Offset.Y -= 0.6f;
    after(6, "crouching");
    after(kSettle, "crouched");
    scene.Walk(scene.Carrier, Vec3d(1.0f, 0.0f, 0.8f));
    after(60, "walked");
    scene.Walk(scene.Carrier, Vec3d::Zero());
    scene.Tick(kSettle);
    EXPECT_TRUE(scene.IsHeld(scene.Carrier));
    EXPECT_TRUE(scene.Drop(scene.Carrier, 5.0f).Accepted());
    after(15, "thrown");
    return moments;
}
} // namespace

TEST(CarryGravity, WhatIsDoneWithACrateIsTheSameOnEveryWallAndSlopeAsOnTheFloor)
{
    constexpr float kSame = 0.006f;
    constexpr float kSameTurn = 0.01f;
    for (const float mass : { 10.0f, 80.0f })
    {
        const std::vector<Moment> onTheFloor = WhatIsDoneWithACrate(Quatf::Identity(), mass);
        ASSERT_EQ(onTheFloor[2].Name, "put down");
        ASSERT_NEAR(onTheFloor[2].Crate.Position.Y, kHalf, 0.03f) << "it lies on the floor again";
        for (const TurnedUp& turn : TurnsOntoAnything())
        {
            const std::vector<Moment> turned = WhatIsDoneWithACrate(turn.Rotation, mass);
            for (std::size_t i = 0; i < onTheFloor.size(); ++i)
            {
                SCOPED_TRACE(turn.Name + ", " + onTheFloor[i].Name + ", " + std::to_string(mass) + " kg");
                EXPECT_LT((turned[i].Crate.Position - onTheFloor[i].Crate.Position).Magnitude(), kSame);
                EXPECT_LT(AngleBetween(turned[i].Crate.Rotation, onTheFloor[i].Crate.Rotation), kSameTurn);
            }
        }
    }
}

// One light enough to lift. Only what holds it writes its gravity: a link is the one other thing that would.
TEST(CarryGravity, ACarIsHeldByItsChassisAndSetDownOnItsWheelsOnEveryWall)
{
    const auto heldAndSetDown = [](const Quatf& turn) {
        OnAFloorTurned<WithVehicles<CarryScene>> scene(turn, 10.0f);
        scene.Body = scene.Drivable(scene.kCar, scene.Floor * scene.At(Vec3d(0.0f, scene.kRide, -3.5f)));
        scene.Entities().template TryGet<RigidBody>(scene.Body)->Mass = 90.0f;
        scene.Tick(2);
        scene.Steer(scene.Body, { .Handbrake = 1.0f });
        EXPECT_TRUE(scene.Take(scene.Carrier, scene.Body).Accepted());
        scene.Tick(kSettle);
        EXPECT_TRUE(scene.IsHeld(scene.Carrier));
        EXPECT_EQ(scene.UpOfBody(), scene.UpOfCarrier());
        std::vector<Transform3f> places{ scene.SeenFromTheFloor(scene.Body) };
        EXPECT_TRUE(scene.Drop(scene.Carrier).Accepted());
        scene.Tick(3 * kSettle);
        places.push_back(scene.SeenFromTheFloor(scene.Body));
        EXPECT_EQ(scene.Simulation().GetUp(scene.BodyOf(scene.Body)), scene.UpOfCarrier());
        return places;
    };
    const std::vector<Transform3f> onTheFloor = heldAndSetDown(Quatf::Identity());
    ASSERT_GT(onTheFloor[0].Position.Y, 1.2f) << "in the air";
    ASSERT_LT(onTheFloor[1].Position.Y, 1.0f) << "on its wheels";
    for (const TurnedUp& turn : TurnsOntoAnything())
    {
        const std::vector<Transform3f> turned = heldAndSetDown(turn.Rotation);
        // Its springs bounce so light a car as it lands, and where it comes to rest is a matter of centimetres.
        const std::pair<const char*, float> moments[] = { { "held", 0.01f }, { "set down", 0.05f } };
        for (std::size_t i = 0; i < turned.size(); ++i)
        {
            SCOPED_TRACE(turn.Name + ", " + moments[i].first);
            EXPECT_LT((turned[i].Position - onTheFloor[i].Position).Magnitude(), moments[i].second);
            EXPECT_LT(AngleBetween(turned[i].Rotation, onTheFloor[i].Rotation), moments[i].second);
        }
    }
}

TEST(CarryGravity, WhatIsLetGoFallsAsItWasHeldWhateverBecomesOfItsCarriersGravity)
{
    OnAFloorTurned<CarryScene> scene(kOntoTheWall, 10.0f);
    ASSERT_EQ(scene.UpOfBody(), Vec3d::Up()) << "it lay there with the World's gravity";
    ASSERT_TRUE(scene.Take(scene.Carrier, scene.Body).Accepted());
    scene.Tick(kSettle);
    EXPECT_EQ(scene.UpOfBody(), scene.UpOfCarrier());
    const std::uint32_t relocated = RelocationSerialOf(scene.Reader(), scene.Body);

    ASSERT_TRUE(scene.Drop(scene.Carrier).Accepted());
    ASSERT_TRUE(SetGravityAndTurnBody(scene.Entities(), scene.Carrier, Quatf::Identity(), { "test" }));
    scene.Tick(kSettle);
    ASSERT_EQ(scene.UpOfCarrier(), Vec3d::Up());
    EXPECT_EQ(scene.UpOfBody(), scene.Floor.Rotation.RotateVector(Vec3d::Up()));
    EXPECT_NEAR(scene.SeenFromTheFloor(scene.Body).Position.Y, kHalf, 0.03f) << "on the wall it was taken from";
    EXPECT_EQ(RelocationSerialOf(scene.Reader(), scene.Body), relocated);
}

// From the World's floor onto the wall six metres ahead, and back, with the crate in hand the whole way. What was ahead
// is then underfoot, so the crate has a quarter turn to come round. They look along the wall before they turn back, or
// it would be in front of them.
TEST(CarryGravity, WhatIsHeldTurnsWithItsCarriersGravityAndIsNotFlungByIt)
{
    // How fast this one is brought round its carrier, and no more; put straight where it is held it would go at 100.
    constexpr float kFastestSwing = 12.0f;
    OnAFloorTurned<CarryScene> scene(Quatf::Identity(), 30.0f);
    const Quatf ontoTheWallAhead = TurnedByDegrees(90.0f, 0.0f, 0.0f);
    (void)scene.Solid(scene.Floor * scene.At(Vec3d(0.0f, 0.0f, -6.5f)), Vec3d(20.0f, 20.0f, 0.5f), std::nullopt);
    ASSERT_TRUE(scene.Take(scene.Carrier, scene.Body).Accepted());
    scene.Tick(kSettle);
    for (const Quatf& turn : { ontoTheWallAhead, Quatf::Identity() })
    {
        ASSERT_TRUE(SetGravityAndTurnBody(scene.Entities(), scene.Carrier, turn, { "test" }));
        for (int tick = 0; tick < 3 * kSettle; ++tick)
        {
            scene.Tick();
            ASSERT_TRUE(scene.IsHeld(scene.Carrier)) << tick;
            ASSERT_EQ(scene.UpOfBody(), scene.UpOfCarrier()) << tick;
            const Vec3d carriers = scene.Reader().TryGet<KinematicState>(scene.Carrier)->Velocity;
            const Vec3d crates = scene.Simulation().GetLinearVelocity(scene.BodyOf(scene.Body));
            ASSERT_LT((crates - carriers).Magnitude(), kFastestSwing) << tick;
        }
        EXPECT_LT(scene.Off(), 0.03f);
        scene.Look(scene.Carrier, std::numbers::pi_v<float> / 2.0f);
        scene.Tick(kSettle);
    }
}

TEST(CarryGravity, TheRootOfWhatIsTakenIsGivenTheGravity)
{
    OnAFloorTurned<CarryScene> scene(kOntoTheWall, 10.0f);
    const EntityId root = scene.Place(scene.At(Vec3d::Zero()));
    scene.Entities().AddComponent<Parent>(scene.Body, Parent{ root });
    ASSERT_TRUE(scene.Take(scene.Carrier, scene.Body).Accepted());
    scene.Tick(kSettle);
    EXPECT_EQ(UpOf(scene.Reader(), root), scene.UpOfCarrier());
    EXPECT_FALSE(scene.Reader().HasComponent<GravityFrame>(scene.Body));
    EXPECT_LT(scene.Off(), 0.03f);
}

TEST(CarryGravity, ASaveTakesItUpAgainOnTheWall)
{
    OnAFloorTurned<CarryScene> scene(kOntoTheWall, 10.0f);
    ASSERT_TRUE(scene.Take(scene.Carrier, scene.Body).Accepted());
    scene.Look(scene.Carrier, 0.8f, 0.5f);
    scene.Tick(kSettle);
    const Transform3f before = scene.SeenFromTheFloor(scene.Body);
    const PersistentEntityId carrier = scene.Ref(scene.Carrier).Target;
    const PersistentEntityId body = scene.Ref(scene.Body).Target;
    const std::vector<JsonValue> saved = scene.Save(CarryScene::kHere);
    scene.Unload(CarryScene::kHere);
    scene.Tick();

    scene.Wake(CarryScene::kHere);
    scene.Load(saved, CarryScene::kHere);
    scene.Carrier = scene.Find(carrier);
    scene.Body = scene.Find(body);
    scene.Walk(scene.Carrier, Vec3d::Zero());
    scene.Entities().AddComponent<MotionRequest>(scene.Carrier, MotionRequest{});
    scene.Entities().AddComponent<SupportState>(scene.Carrier, SupportState{});
    scene.Tick(2);
    ASSERT_TRUE(scene.IsHeld(scene.Carrier));
    EXPECT_EQ(scene.UpOfBody(), scene.UpOfCarrier());
    scene.Tick(kSettle);
    const Transform3f after = scene.SeenFromTheFloor(scene.Body);
    EXPECT_LT((after.Position - before.Position).Magnitude(), 0.01f);
    EXPECT_LT(AngleBetween(after.Rotation, before.Rotation), 0.02f);
}

// What another machine carries comes with its gravity from there.
TEST(CarryGravity, AMachineThatOnlyFollowsGivesNothing)
{
    OnAFloorTurned<ClientScene> scene(kOntoTheWall, 10.0f);
    BodyCarry carry{ .Distance = 1.0f, .Frequency = 5.0f, .Damping = 1.0f, .MaxForce = 1500.0f, .MaxTorque = 200.0f };
    carry.Body = scene.Ref(scene.Body);
    scene.Entities().AddComponent<BodyCarry>(scene.Carrier, carry);
    scene.Tick(3);
    ASSERT_TRUE(scene.Verbs.Carrying(scene.Carrier));
    EXPECT_FALSE(scene.Reader().HasComponent<GravityFrame>(scene.Body));
}
