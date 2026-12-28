// PhysicsWorld's vehicles: what a description becomes in the backend, and how a vehicle is made,
// driven and read.

#include <physics/PhysicsWorld.h>

#include <physics/VehicleFaults.h>

#include "HitSource.h"
#include "PhysicsWorldImpl.h"

#include <Jolt/Physics/Body/BodyLock.h>

#include <algorithm>
#include <cassert>
#include <utility>

namespace
{
JPH::LinearCurve CurveOf(const TyreGrip& grip, float slipUnits)
{
    JPH::LinearCurve curve;
    curve.Reserve(3);
    curve.AddPoint(0.0f, 0.0f);
    curve.AddPoint(grip.PeakSlip * slipUnits, grip.Peak);
    curve.AddPoint(grip.SlidingSlip * slipUnits, grip.Sliding);
    return curve;
}

void SetMount(JPH::WheelSettings& wheel, const VehicleWheelMount& mount)
{
    wheel.mPosition = ToJph(mount.Position);
    wheel.mSuspensionDirection = ToJph(Vec3d::Down());
    wheel.mSteeringAxis = ToJph(Vec3d::Up());
    wheel.mWheelUp = ToJph(Vec3d::Up());
    wheel.mWheelForward = ToJph(Vec3d::Forward());
    wheel.mSuspensionMinLength = mount.Suspension.MinLength;
    wheel.mSuspensionMaxLength = mount.Suspension.MaxLength;
    wheel.mSuspensionSpring = JPH::SpringSettings(JPH::ESpringMode::FrequencyAndDamping, mount.Suspension.FrequencyHz,
                                                  mount.Suspension.DampingRatio);
    wheel.mRadius = mount.Radius;
    wheel.mWidth = mount.Width;
}

JPH::WheelSettings* WheelOf(const VehicleTrackDesc& track, const VehicleWheelMount& mount)
{
    auto* const wheel = new JPH::WheelSettingsTV;
    SetMount(*wheel, mount);
    wheel->mLongitudinalFriction = track.GripAlong;
    wheel->mLateralFriction = track.GripAcross;
    return wheel;
}

JPH::WheelSettings* WheelOf(const VehicleWheelDesc& desc)
{
    auto* const wheel = new JPH::WheelSettingsWV;
    SetMount(*wheel, desc.Mount);
    wheel->mInertia = desc.Inertia;
    wheel->mMaxSteerAngle = desc.MaxSteer;
    wheel->mMaxBrakeTorque = desc.MaxBrakeTorque;
    wheel->mMaxHandBrakeTorque = desc.MaxHandbrakeTorque;
    wheel->mLongitudinalFriction = CurveOf(desc.Along, 1.0f);
    wheel->mLateralFriction = CurveOf(desc.Across, JPH::RadiansToDegrees(1.0f));
    return wheel;
}

void SetEngine(JPH::VehicleEngineSettings& engine, const VehicleEngineDesc& desc)
{
    engine.mMaxTorque = desc.MaxTorque;
    engine.mMinRPM = desc.MinRpm;
    engine.mMaxRPM = desc.MaxRpm;
    engine.mInertia = desc.Inertia;
    engine.mNormalizedTorque.Clear();
    engine.mNormalizedTorque.AddPoint(0.0f, desc.TorqueAtRest);
    engine.mNormalizedTorque.AddPoint(desc.TorquePeak, 1.0f);
    engine.mNormalizedTorque.AddPoint(1.0f, desc.TorqueAtMax);
}

void SetGears(JPH::VehicleTransmissionSettings& gears, const VehicleGearsDesc& desc)
{
    gears.mGearRatios.assign(desc.Forward.begin(), desc.Forward.end());
    gears.mReverseGearRatios.clear();
    for (const float ratio : desc.Reverse)
        gears.mReverseGearRatios.push_back(-ratio);
    gears.mShiftUpRPM = desc.ShiftUpRpm;
    gears.mShiftDownRPM = desc.ShiftDownRpm;
    gears.mSwitchTime = desc.ShiftSeconds;
    gears.mClutchReleaseTime = desc.ClutchSeconds;
    gears.mSwitchLatency = desc.RestSeconds;
    gears.mClutchStrength = desc.ClutchStrength;
}

void SetDifferentials(JPH::WheeledVehicleControllerSettings& drive, const WheeledVehicleDesc& desc)
{
    float shares = 0.0f;
    for (const VehicleDifferentialDesc& differential : desc.Differentials)
        shares += differential.TorqueShare;
    for (const VehicleDifferentialDesc& differential : desc.Differentials)
    {
        JPH::VehicleDifferentialSettings& settings = drive.mDifferentials.emplace_back();
        settings.mLeftWheel = differential.LeftWheel ? static_cast<int>(*differential.LeftWheel) : -1;
        settings.mRightWheel = differential.RightWheel ? static_cast<int>(*differential.RightWheel) : -1;
        settings.mDifferentialRatio = differential.Ratio;
        settings.mLeftRightSplit = differential.RightShare;
        settings.mLimitedSlipRatio = Bounded(differential.MaxSlipRatio);
        settings.mEngineTorqueRatio = differential.TorqueShare / shares;
    }
    drive.mDifferentialLimitedSlipRatio = Bounded(desc.MaxSlipRatio);
}

void AddTrack(JPH::VehicleConstraintSettings& vehicle, JPH::VehicleTrackSettings& track, const VehicleTrackDesc& desc)
{
    const JPH::uint first = static_cast<JPH::uint>(vehicle.mWheels.size());
    track.mDrivenWheel = first + desc.DrivenWheel;
    track.mInertia = desc.Inertia;
    track.mMaxBrakeTorque = desc.MaxBrakeTorque;
    track.mDifferentialRatio = desc.Ratio;
    for (const VehicleWheelMount& mount : desc.Wheels)
    {
        track.mWheels.push_back(static_cast<JPH::uint>(vehicle.mWheels.size()));
        vehicle.mWheels.push_back(WheelOf(desc, mount));
    }
}

JPH::VehicleConstraintSettings SettingsFor(float maxLean)
{
    JPH::VehicleConstraintSettings settings;
    settings.mUp = ToJph(Vec3d::Up());
    settings.mForward = ToJph(Vec3d::Forward());
    settings.mMaxPitchRollAngle = maxLean;
    return settings;
}

DrivenVehicle* MakeVehicle(const WheeledVehicleDesc& desc, JPH::Body& chassis, const PhysicsWorldImpl& world)
{
    JPH::VehicleConstraintSettings settings = SettingsFor(desc.MaxLean);
    for (const VehicleWheelDesc& wheel : desc.Wheels)
        settings.mWheels.push_back(WheelOf(wheel));
    auto* const drive = new JPH::WheeledVehicleControllerSettings;
    settings.mController = drive;
    SetEngine(drive->mEngine, desc.Engine);
    SetGears(drive->mTransmission, desc.Gears);
    SetDifferentials(*drive, desc);
    return new DrivenVehicle(chassis, settings, world.PairFilters, world.Gravities);
}

DrivenVehicle* MakeVehicle(const TrackedVehicleDesc& desc, JPH::Body& chassis, const PhysicsWorldImpl& world)
{
    JPH::VehicleConstraintSettings settings = SettingsFor(desc.MaxLean);
    auto* const drive = new JPH::TrackedVehicleControllerSettings;
    settings.mController = drive;
    SetEngine(drive->mEngine, desc.Engine);
    SetGears(drive->mTransmission, desc.Gears);
    AddTrack(settings, drive->mTracks[static_cast<int>(JPH::ETrackSide::Left)], desc.Left);
    AddTrack(settings, drive->mTracks[static_cast<int>(JPH::ETrackSide::Right)], desc.Right);
    return new DrivenVehicle(chassis, settings, world.PairFilters, world.Gravities,
                             TrackSteering{ .InnerTrackSpeed = desc.InnerTrackSpeed, .PivotSpeed = desc.PivotSpeed });
}

const JPH::Ref<DrivenVehicle>* VehicleAt(const PhysicsWorld& world, PhysicsConstraintId id)
{
    return world.IsConstraintValid(id)
        ? std::get_if<JPH::Ref<DrivenVehicle>>(&world.Internal().Constraints[id.Index].Held)
        : nullptr;
}

template <typename Desc>
PhysicsConstraintId AddVehicle(PhysicsWorld& world, const Desc& desc)
{
    PhysicsWorldImpl& impl = world.Internal();
    JPH::Ref<DrivenVehicle> vehicle;
    if (FaultOf(desc) == VehicleFault::None && world.CanCarryVehicle(desc.Chassis))
    {
        const JPH::BodyLockWrite lock(impl.System.GetBodyLockInterface(), ToJph(desc.Chassis));
        vehicle = MakeVehicle(desc, lock.GetBody(), impl);
    }
    if (vehicle == nullptr)
    {
        assert(false && "A vehicle needs a live dynamic body that is no other vehicle's, and a usable description "
                        "(docs/physics/vehicles.md)");
        return PhysicsConstraintId{};
    }
    impl.System.GetBodyInterface().SetShape(ToJph(desc.Chassis), vehicle->ShapeWithWheels(), false,
                                            JPH::EActivation::DontActivate);
    impl.System.AddStepListener(vehicle);
    world.WakeBody(desc.Chassis);
    return impl.HoldConstraint(*vehicle, kFirstVehiclePriority + impl.VehiclesMade++, vehicle);
}
} // namespace

const DrivenVehicle* VehicleOn(const PhysicsWorldImpl& impl, PhysicsBodyId body)
{
    for (const ConstraintSlot& slot : impl.Constraints)
        if (const auto* const vehicle = std::get_if<JPH::Ref<DrivenVehicle>>(&slot.Held);
            vehicle != nullptr && ChassisOf(**vehicle) == body)
            return vehicle->GetPtr();
    return nullptr;
}

PhysicsConstraintId PhysicsWorld::AddWheeledVehicle(const WheeledVehicleDesc& desc)
{
    return AddVehicle(*this, desc);
}

PhysicsConstraintId PhysicsWorld::AddTrackedVehicle(const TrackedVehicleDesc& desc)
{
    return AddVehicle(*this, desc);
}

bool PhysicsWorld::CanCarryVehicle(PhysicsBodyId chassis) const
{
    const JPH::BodyInterface& bodies = Impl->System.GetBodyInterface();
    if (!bodies.IsAdded(ToJph(chassis)) || bodies.GetMotionType(ToJph(chassis)) != JPH::EMotionType::Dynamic)
        return false;
    return VehicleOn(*Impl, chassis) == nullptr;
}

void PhysicsWorld::ApplyVehicleControls(PhysicsConstraintId id, const VehicleControls& controls)
{
    const JPH::Ref<DrivenVehicle>* const vehicle = VehicleAt(*this, id);
    if (vehicle != nullptr && (*vehicle)->Apply(controls))
        WakeBody(ChassisOf(**vehicle));
}

SavedVehicleState PhysicsWorld::SaveVehicleState(PhysicsConstraintId id) const
{
    const JPH::Ref<DrivenVehicle>* const vehicle = VehicleAt(*this, id);
    return vehicle != nullptr ? (*vehicle)->Save() : SavedVehicleState{};
}

bool PhysicsWorld::RestoreVehicleState(PhysicsConstraintId id, const SavedVehicleState& state)
{
    const JPH::Ref<DrivenVehicle>* const vehicle = VehicleAt(*this, id);
    if (vehicle == nullptr || !(*vehicle)->Restore(state))
        return false;
    WakeBody(ChassisOf(**vehicle));
    return true;
}

VehicleReading PhysicsWorld::ReadVehicle(PhysicsConstraintId id) const
{
    VehicleReading reading;
    const JPH::Ref<DrivenVehicle>* const held = VehicleAt(*this, id);
    if (held == nullptr)
        return reading;
    const DrivenVehicle& vehicle = **held;
    reading.EngineRpm = vehicle.Engine().GetCurrentRPM();
    reading.Gear = vehicle.Gears().GetCurrentGear();
    reading.ForwardSpeed = vehicle.ForwardSpeed();
    reading.WheelCount = vehicle.GetWheels().size();
    for (std::size_t index = 0; index < reading.WheelCount; ++index)
    {
        const JPH::Wheel& wheel = *vehicle.GetWheels()[index];
        const JPH::Mat44 pose = vehicle.GetWheelLocalTransform(static_cast<JPH::uint>(index), ToJph(Vec3d::Right()),
                                                               ToJph(Vec3d::Up()));
        reading.Wheels[index] = {
            .Pose = { FromJph(pose.GetTranslation()), FromJph(pose.GetQuaternion()) },
            .Ground = FromJph(wheel.GetContactBodyID()),
            .GroundEntity = SourceOfHit(*Impl, wheel.GetContactBodyID(), wheel.GetContactSubShapeID()).Entity,
        };
    }
    return reading;
}
