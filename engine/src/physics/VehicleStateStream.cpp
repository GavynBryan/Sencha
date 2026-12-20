#include "VehicleStateStream.h"

#include "DescriptionFaults.h"
#include "DrivenVehicle.h"
#include "PhysicsWorldImpl.h"

#include <Jolt/Physics/StateRecorder.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstring>

namespace
{
static_assert(sizeof(Vec3d) == 3 * sizeof(float), "the backend streams a vector as three floats");
static_assert(kStreamsAreKnown, "read VehicleConstraint::SaveState and its controllers' and wheels' again");

// Held in place, and read and written from one point that moves on.
class StateBuffer final : public JPH::StateRecorder
{
public:
    void WriteBytes(const void* data, std::size_t count) override
    {
        if (std::byte* const at = Advance(count))
            std::memcpy(at, data, count);
    }

    void ReadBytes(void* data, std::size_t count) override
    {
        if (const std::byte* const at = Advance(count))
            std::memcpy(data, at, count);
    }

    bool IsEOF() const override { return Failed; }
    bool IsFailed() const override { return Failed; }

    [[nodiscard]] std::size_t Place() const { return Next; }
    void Rewind() { Next = 0; }

private:
    std::byte* Advance(std::size_t count)
    {
        Failed |= count > Bytes.size() - Next;
        if (Failed)
            return nullptr;
        Next += count;
        return Bytes.data() + (Next - count);
    }

    // Twice what kMaxVehicleWheels wheels come to.
    std::array<std::byte, 1536> Bytes{};
    std::size_t Next = 0;
    bool Failed = false;
};

template <typename Part>
void Pass(StateBuffer& stream)
{
    Part ignored{};
    stream.Read(ignored);
}

template <typename Each>
void ForEachEnginePart(SavedVehicleState& state, Each each)
{
    each(state.EngineRpm);
    each(state.Gear);
    each(state.Clutch);
    each(state.ShiftSecondsLeft);
    each(state.ClutchSecondsLeft);
    each(state.RestSecondsLeft);
}

template <typename Each>
void ForEachDrivePart(const WheelDrive&, SavedVehicleState& state, Each each)
{
    each(state.ImpulseSeconds);
    ForEachEnginePart(state, each);
}

template <typename Each>
void ForEachDrivePart(const TrackDrive&, SavedVehicleState& state, Each each)
{
    ForEachEnginePart(state, each);
    for (float& spin : state.TrackSpins)
        each(spin);
}

// Gives `each` the parts worth keeping, in the order VehicleConstraint::SaveState writes them in 5.5.0.
// What is passed over is the controls, given again each tick, and the contacts, found again each step.
template <typename Each>
void ForEachPart(StateBuffer& stream, const DrivenVehicle& vehicle, SavedVehicleState& state, Each each)
{
    Pass<bool>(stream);                 // whether the constraint is enabled
    Pass<std::array<float, 4>>(stream); // the controls, as many for either drive
    std::visit([&](const auto& drive) { ForEachDrivePart(drive, state, each); }, vehicle.Drive());
    for (std::size_t index = 0; index < vehicle.GetWheels().size(); ++index)
    {
        SavedVehicleWheel& wheel = state.Wheels[index];
        each(wheel.Spin);
        each(wheel.Angle);
        Pass<JPH::BodyID>(stream);
        Pass<JPH::RVec3>(stream); // where it touches
        Pass<JPH::Vec3>(stream);  // the normal there
        Pass<JPH::Vec3>(stream);  // and the way across
        Pass<float>(stream);      // how long its suspension is
        each(wheel.SuspensionImpulse);
        each(wheel.StopImpulse);
        each(wheel.AlongImpulse);
        each(wheel.AcrossImpulse);
    }
    each(state.LeanAxis);
    each(state.LeanImpulse);
    Pass<JPH::uint>(stream); // a count of steps, for staggering casts
}

bool IsWithin(float value, float least, float most)
{
    return value >= least && value <= most;
}

// What the backend asserts of an axis, squared.
constexpr float kAxisTolerance = 1.0e-4f;

bool IsUsable(const SavedVehicleWheel& wheel)
{
    return std::isfinite(wheel.Spin + wheel.Angle + wheel.SuspensionImpulse + wheel.StopImpulse + wheel.AlongImpulse
                         + wheel.AcrossImpulse);
}
} // namespace

SavedVehicleState ReadState(const DrivenVehicle& vehicle)
{
    StateBuffer stream;
    static_cast<const JPH::Constraint&>(vehicle).SaveState(stream);
    [[maybe_unused]] const std::size_t end = stream.Place();
    stream.Rewind();
    SavedVehicleState state;
    ForEachPart(stream, vehicle, state, [&stream](auto& part) { stream.Read(part); });
    assert(!stream.IsFailed() && stream.Place() == end && "the backend streams a vehicle's state in another order");
    return state;
}

void WriteState(DrivenVehicle& vehicle, SavedVehicleState state)
{
    StateBuffer stream;
    static_cast<const JPH::Constraint&>(vehicle).SaveState(stream);
    stream.Rewind();
    ForEachPart(stream, vehicle, state, [&stream](const auto& part) { stream.Write(part); });
    stream.Rewind();
    static_cast<JPH::Constraint&>(vehicle).RestoreState(stream);
}

bool CouldBeOf(const DrivenVehicle& vehicle, const SavedVehicleState& state)
{
    const JPH::VehicleEngine& engine = vehicle.Engine();
    const JPH::VehicleTransmission& gears = vehicle.Gears();
    const bool drives = IsWithin(state.EngineRpm, engine.mMinRPM, engine.mMaxRPM)
        && state.Gear >= -static_cast<int>(gears.mReverseGearRatios.size())
        && state.Gear <= static_cast<int>(gears.mGearRatios.size());
    const bool shifts = IsWithin(state.Clutch, 0.0f, 1.0f) && IsWithin(state.ShiftSecondsLeft, 0.0f, gears.mSwitchTime)
        && IsWithin(state.ClutchSecondsLeft, 0.0f, gears.mClutchReleaseTime)
        && IsWithin(state.RestSecondsLeft, 0.0f, gears.mSwitchLatency);
    const bool leans = ToJph(state.LeanAxis).IsNormalized(kAxisTolerance) && std::isfinite(state.LeanImpulse);
    const bool pushes = std::isfinite(state.ImpulseSeconds) && state.ImpulseSeconds >= 0.0f
        && std::isfinite(state.TrackSpins[0] + state.TrackSpins[1]);
    return drives && shifts && leans && pushes
        && std::ranges::all_of(state.Wheels, [](const SavedVehicleWheel& wheel) { return IsUsable(wheel); });
}
