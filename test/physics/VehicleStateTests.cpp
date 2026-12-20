// A vehicle's saved state with its chassis's pose and velocities is all that its next step starts from.

#include "VehicleScene.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <functional>
#include <limits>
#include <utility>

namespace
{
using namespace VehicleScene;

constexpr EntityId kOther{ 3, 1 };

enum class On
{
    Wheels,
    Tracks,
};

// Held to a lean it reaches in a turn.
PhysicsConstraintId AddLeaning(PhysicsWorld& world, auto desc)
{
    desc.MaxLean = 0.04f;
    if constexpr (requires { desc.Wheels; })
        return world.AddWheeledVehicle(desc);
    else
        return world.AddTrackedVehicle(desc);
}

// Dropped from a height, so that its springs meet their stops.
struct CarRun
{
    explicit CarRun(On on = On::Wheels, const Vec3d& start = Vec3d(0.0f, 2.0f, 0.0f), int othersFirst = 0)
    {
        for (int other = 0; other < othersFirst; ++other)
            (void)World.AddBody(Crate(Vec3d(200.0f, 10.0f, 3.0f * static_cast<float>(other)), kOther));
        (void)World.AddBody(Plain());
        TheCar.Chassis = World.AddBody(Chassis(start));
        TheCar.Vehicle = on == On::Wheels ? AddLeaning(World, CarOn(TheCar.Chassis))
                                          : AddLeaning(World, TankOn(TheCar.Chassis));
    }

    void DriveCourse(int fromTick, int ticks)
    {
        for (int tick = fromTick; tick < fromTick + ticks; ++tick)
            Drive(World, TheCar, Course(tick), 1);
    }

    [[nodiscard]] SavedVehicleState Save() const { return World.SaveVehicleState(TheCar.Vehicle); }

    PhysicsWorld World;
    Car TheCar;
};

void CopyBody(const CarRun& from, CarRun& to)
{
    const BodyTransform pose = from.World.GetBodyTransform(from.TheCar.Chassis);
    to.World.TeleportBody(to.TheCar.Chassis, pose.Position, pose.Rotation);
    to.World.SetLinearVelocity(to.TheCar.Chassis, from.World.GetLinearVelocity(from.TheCar.Chassis));
    to.World.SetAngularVelocity(to.TheCar.Chassis, from.World.GetAngularVelocity(from.TheCar.Chassis));
}

// The furthest apart the two get over `ticks` of the same controls.
float FurthestApart(CarRun& a, CarRun& b, int fromTick, int ticks)
{
    float furthest = 0.0f;
    for (int tick = fromTick; tick < fromTick + ticks; ++tick)
    {
        a.DriveCourse(tick, 1);
        b.DriveCourse(tick, 1);
        furthest = std::max(furthest, (Place(a.World, a.TheCar) - Place(b.World, b.TheCar)).Magnitude());
    }
    return furthest;
}

using Edit = std::function<void(SavedVehicleState&)>;

Edit OfEachWheel(float SavedVehicleWheel::*part)
{
    return [part](SavedVehicleState& state) {
        for (SavedVehicleWheel& wheel : state.Wheels)
            wheel.*part = 0.0f;
    };
}

// How far apart a run and one restored from it at `tick` get in the `ticks` after.
float ApartAfterRestoring(On on, int tick, int ticks, const Edit& edit = [](SavedVehicleState&) {})
{
    CarRun original(on);
    original.DriveCourse(0, tick);
    CarRun restored(on, Vec3d(40.0f, 3.0f, 7.0f), 3);
    restored.DriveCourse(500, 20);
    SavedVehicleState state = original.Save();
    edit(state);
    CopyBody(original, restored);
    EXPECT_TRUE(restored.World.RestoreVehicleState(restored.TheCar.Vehicle, state));
    EXPECT_EQ(restored.Save(), state) << "what is put back is what was saved";
    return FurthestApart(original, restored, tick, ticks);
}

// Airborne, landing on its stops, pulling, leaning at its limit, changing gear, braking and reversing.
constexpr int kTicks[] = { 10, 31, 60, 101, 140, 148, 200, 282, 340 };

bool ShowsWithout(On on, const Edit& drop)
{
    return std::ranges::any_of(kTicks, [&](int tick) { return ApartAfterRestoring(on, tick, 60, drop) > 0.0f; });
}

class VehicleStateOn : public testing::TestWithParam<On>
{
};
INSTANTIATE_TEST_SUITE_P(Either, VehicleStateOn, testing::Values(On::Wheels, On::Tracks),
                         [](const auto& on) { return on.param == On::Wheels ? "Wheels" : "Tracks"; });
} // namespace

TEST_P(VehicleStateOn, TwoWorldsDrivenAlikeFromItStayTogether)
{
    for (const int tick : kTicks)
        EXPECT_EQ(ApartAfterRestoring(GetParam(), tick, 600), 0.0f) << "from tick " << tick;
}

// Leaving any of it out shows at one of those moments.
TEST_P(VehicleStateOn, EveryPartOfItIsNeeded)
{
    const std::pair<const char*, Edit> dropped[] = {
        { "engine speed", [](auto& state) { state.EngineRpm = VehicleEngineDesc{}.MinRpm; } },
        { "gear", [](auto& state) { state.Gear = 0; } },
        { "clutch", [](auto& state) { state.Clutch = 1.0f; } },
        { "shift", [](auto& state) { state.ShiftSecondsLeft = 0.0f; } },
        { "clutch time", [](auto& state) { state.ClutchSecondsLeft = 0.0f; } },
        { "rest", [](auto& state) { state.RestSecondsLeft = 0.0f; } },
        { "lean impulse", [](auto& state) { state.LeanImpulse = 0.0f; } },
        { "angle", OfEachWheel(&SavedVehicleWheel::Angle) },
        { "suspension impulse", OfEachWheel(&SavedVehicleWheel::SuspensionImpulse) },
        { "stop impulse", OfEachWheel(&SavedVehicleWheel::StopImpulse) },
        { "impulse across", OfEachWheel(&SavedVehicleWheel::AcrossImpulse) },
    };
    for (const auto& [name, drop] : dropped)
        EXPECT_TRUE(ShowsWithout(GetParam(), drop)) << name;
}

// A track's speed gives its wheels theirs, and it starts from no impulse along the ground.
TEST(VehicleState, EachDriveNeedsWhatIsItsOwn)
{
    const Edit spins = OfEachWheel(&SavedVehicleWheel::Spin);
    const Edit seconds = [](SavedVehicleState& state) { state.ImpulseSeconds = 0.0f; };
    EXPECT_TRUE(ShowsWithout(On::Wheels, spins));
    EXPECT_TRUE(ShowsWithout(On::Wheels, seconds));
    EXPECT_TRUE(ShowsWithout(On::Wheels, OfEachWheel(&SavedVehicleWheel::AlongImpulse)));
    EXPECT_TRUE(ShowsWithout(On::Tracks, [](SavedVehicleState& state) { state.TrackSpins[0] = 0.0f; }));
    EXPECT_TRUE(ShowsWithout(On::Tracks, [](SavedVehicleState& state) { state.TrackSpins[1] = 0.0f; }));
}

// Exactly upside down, no way back to upright is nearer than another: it is kept from turning about the
// axis it had, and from no other.
TEST(VehicleState, TheLeanAxisIsNeededWhereTheChassisGivesNone)
{
    const Vec3d x(1.0f, 0.0f, 0.0f);
    const Vec3d z(0.0f, 0.0f, 1.0f);
    for (const auto& [axis, other] : { std::pair{ x, z }, std::pair{ z, x } })
    {
        CarRun run;
        run.World.TeleportBody(run.TheCar.Chassis, Vec3d(0.0f, 20.0f, 0.0f), Quatf(0.0f, 0.0f, 1.0f, 0.0f));
        run.World.SetAngularVelocity(run.TheCar.Chassis, x + z);
        SavedVehicleState state = run.Save();
        state.LeanAxis = axis;
        ASSERT_TRUE(run.World.RestoreVehicleState(run.TheCar.Vehicle, state));
        run.World.Step(kDt);
        const Vec3d turning = run.World.GetAngularVelocity(run.TheCar.Chassis);
        EXPECT_NEAR(turning.Dot(axis), 0.0f, 0.01f);
        EXPECT_NEAR(turning.Dot(other), 1.0f, 0.1f);
    }
}

// The backend alone would start a world's first step from no impulses at all.
TEST(VehicleState, AWorldThatNeverSteppedTakesItUpToo)
{
    CarRun original;
    original.DriveCourse(0, 140);
    CarRun restored;
    CopyBody(original, restored);
    ASSERT_TRUE(restored.World.RestoreVehicleState(restored.TheCar.Vehicle, original.Save()));
    EXPECT_EQ(FurthestApart(original, restored, 140, 600), 0.0f);
}

// One datagram has room for it beside everything else that is sent of a body.
TEST(VehicleState, IsOfAFixedSize)
{
    EXPECT_EQ(sizeof(SavedVehicleWheel), 24u);
    EXPECT_EQ(sizeof(SavedVehicleState), 52u + kMaxVehicleWheels * sizeof(SavedVehicleWheel));
}

TEST(VehicleState, OneItCouldNotBeInIsRefusedAndChangesNothing)
{
    constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
    CarRun run;
    run.DriveCourse(0, 100);
    const SavedVehicleState before = run.Save();
    const Edit spoils[] = {
        [](auto& state) { state.Gear = 6; },
        [](auto& state) { state.Gear = -2; },
        [](auto& state) { state.EngineRpm = 6001.0f; },
        [](auto& state) { state.EngineRpm = kNaN; },
        [](auto& state) { state.Clutch = 1.5f; },
        [](auto& state) { state.ShiftSecondsLeft = 60.0f; },
        [](auto& state) { state.ClutchSecondsLeft = -1.0f; },
        [](auto& state) { state.RestSecondsLeft = kNaN; },
        [](auto& state) { state.ImpulseSeconds = kNaN; },
        [](auto& state) { state.LeanAxis.Y = kNaN; },
        [](auto& state) { state.LeanAxis = Vec3d::Zero(); },
        [](auto& state) { state.LeanAxis = Vec3d(0.0f, 2.0f, 0.0f); },
        [](auto& state) { state.LeanImpulse = kNaN; },
        [](auto& state) { state.Wheels[3].AcrossImpulse = kNaN; },
        [](auto& state) { state.TrackSpins[1] = kNaN; },
    };
    for (const Edit& spoil : spoils)
    {
        SCOPED_TRACE(&spoil - spoils);
        SavedVehicleState state = before;
        spoil(state);
        EXPECT_FALSE(run.World.RestoreVehicleState(run.TheCar.Vehicle, state));
        EXPECT_EQ(run.Save(), before);
    }
}

TEST(VehicleState, RestoringWakesTheVehicle)
{
    PhysicsWorld world;
    (void)world.AddBody(Plain());
    const Car car = AddCar(world);
    Drive(world, car, {}, 240);
    ASSERT_FALSE(world.IsBodyActive(car.Chassis));
    EXPECT_TRUE(world.RestoreVehicleState(car.Vehicle, world.SaveVehicleState(car.Vehicle)));
    EXPECT_TRUE(world.IsBodyActive(car.Chassis));
}
