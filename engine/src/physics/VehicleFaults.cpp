#include <physics/VehicleFaults.h>

#include "DescriptionFaults.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <numbers>
#include <span>

namespace
{
constexpr float kHalfTurn = std::numbers::pi_v<float>;

bool AreAboveZero(std::span<const float> values)
{
    return std::ranges::all_of(values, [](float value) { return std::isfinite(value) && value > 0.0f; });
}

bool AreZeroOrMore(std::initializer_list<float> values)
{
    return std::ranges::all_of(values, [](float value) { return std::isfinite(value) && value >= 0.0f; });
}

VehicleFault FaultUnless(bool usable, VehicleFault fault)
{
    return usable ? VehicleFault::None : fault;
}

VehicleFault FaultOf(const VehicleSuspension& suspension)
{
    return FaultUnless(IsUsableSpring(suspension.FrequencyHz, suspension.DampingRatio)
                           && AreZeroOrMore({ suspension.MinLength, suspension.MaxLength })
                           && suspension.MinLength < suspension.MaxLength,
                       VehicleFault::Suspension);
}

VehicleFault FaultOf(const VehicleWheelMount& mount)
{
    return FirstFault({ FaultUnless(IsUsable(mount.Position) && AreAboveZero(std::array{ mount.Radius, mount.Width }),
                                    VehicleFault::WheelMount),
                        FaultOf(mount.Suspension) });
}

VehicleFault FaultOf(const TyreGrip& grip)
{
    return FaultUnless(AreAboveZero(std::array{ grip.PeakSlip, grip.SlidingSlip })
                           && AreZeroOrMore({ grip.Peak, grip.Sliding }) && grip.PeakSlip < grip.SlidingSlip,
                       VehicleFault::Grip);
}

VehicleFault FaultOf(const VehicleWheelDesc& wheel)
{
    const bool usable = AreAboveZero(std::array{ wheel.Inertia })
        && AreZeroOrMore({ wheel.MaxBrakeTorque, wheel.MaxHandbrakeTorque })
        && std::abs(wheel.MaxSteer) <= 0.5f * kHalfTurn;
    return FirstFault({ FaultOf(wheel.Mount), FaultUnless(usable, VehicleFault::Wheel), FaultOf(wheel.Along),
                        FaultOf(wheel.Across) });
}

VehicleFault FaultOf(const VehicleEngineDesc& engine)
{
    const bool turns = AreAboveZero(std::array{ engine.MinRpm, engine.MaxRpm, engine.Inertia })
        && engine.MinRpm < engine.MaxRpm;
    const bool pulls = AreZeroOrMore({ engine.MaxTorque, engine.TorqueAtRest, engine.TorqueAtMax })
        && engine.TorquePeak > 0.0f && engine.TorquePeak < 1.0f;
    return FaultUnless(turns && pulls, VehicleFault::Engine);
}

VehicleFault FaultOf(const VehicleGearsDesc& gears)
{
    const bool usable = !gears.Forward.empty() && !gears.Reverse.empty() && AreAboveZero(gears.Forward)
        && AreAboveZero(gears.Reverse) && AreAboveZero(std::array{ gears.ClutchStrength })
        && AreZeroOrMore({ gears.ShiftSeconds, gears.ClutchSeconds, gears.RestSeconds });
    return FaultUnless(usable, VehicleFault::Gears);
}

VehicleFault ShiftSpeedFault(const VehicleGearsDesc& gears, const VehicleEngineDesc& engine)
{
    return FaultUnless(gears.ShiftDownRpm > 0.0f && gears.ShiftDownRpm < gears.ShiftUpRpm
                           && gears.ShiftUpRpm < engine.MaxRpm,
                       VehicleFault::ShiftSpeeds);
}

VehicleFault FaultOf(const VehicleDifferentialDesc& differential)
{
    const bool usable = AreAboveZero(std::array{ differential.Ratio }) && AreZeroOrMore({ differential.TorqueShare })
        && differential.RightShare >= 0.0f && differential.RightShare <= 1.0f && differential.MaxSlipRatio > 1.0f;
    return FaultUnless(usable, VehicleFault::Differentials);
}

VehicleFault FaultOf(const VehicleTrackDesc& track)
{
    const bool usable = track.DrivenWheel < track.Wheels.size()
        && AreAboveZero(std::array{ track.Inertia, track.Ratio })
        && AreZeroOrMore({ track.MaxBrakeTorque, track.GripAlong, track.GripAcross });
    return FaultUnless(usable, VehicleFault::Track);
}

// The first of any of them.
template <typename Part>
VehicleFault FaultOfAny(const std::vector<Part>& parts)
{
    for (const Part& part : parts)
        if (const VehicleFault fault = FaultOf(part); fault != VehicleFault::None)
            return fault;
    return VehicleFault::None;
}

// Each drives a wheel there is, no wheel is driven twice, and some torque goes somewhere.
VehicleFault DriveFault(const WheeledVehicleDesc& desc)
{
    std::array<bool, kMaxVehicleWheels> driven{};
    float shares = 0.0f;
    for (const VehicleDifferentialDesc& differential : desc.Differentials)
    {
        if (!differential.LeftWheel && !differential.RightWheel)
            return VehicleFault::Differentials;
        for (const std::optional<std::uint32_t>& wheel : { differential.LeftWheel, differential.RightWheel })
        {
            if (!wheel)
                continue;
            if (*wheel >= desc.Wheels.size() || driven[*wheel])
                return VehicleFault::Differentials;
            driven[*wheel] = true;
        }
        shares += differential.TorqueShare;
    }
    return FaultUnless(shares > 0.0f && desc.MaxSlipRatio > 1.0f, VehicleFault::Differentials);
}

VehicleFault WheelCountFault(std::size_t count)
{
    return FaultUnless(count > 0 && count <= kMaxVehicleWheels, VehicleFault::WheelCount);
}

VehicleFault LeanFault(float maxLean)
{
    return FaultUnless(maxLean > 0.0f && maxLean <= kHalfTurn, VehicleFault::Lean);
}
} // namespace

VehicleFault FaultOf(const WheeledVehicleDesc& desc)
{
    // The count first: the rest looks wheels up.
    const VehicleFault count = WheelCountFault(desc.Wheels.size());
    if (count != VehicleFault::None)
        return count;
    return FirstFault({ FaultOfAny(desc.Wheels), FaultOf(desc.Engine), FaultOf(desc.Gears),
                        ShiftSpeedFault(desc.Gears, desc.Engine), FaultOfAny(desc.Differentials), DriveFault(desc),
                        LeanFault(desc.MaxLean) });
}

VehicleFault FaultOf(const TrackedVehicleDesc& desc)
{
    const bool steers = desc.InnerTrackSpeed > 0.0f && desc.InnerTrackSpeed <= 1.0f
        && AreAboveZero(std::array{ desc.PivotSpeed });
    return FirstFault({ WheelCountFault(desc.Left.Wheels.size() + desc.Right.Wheels.size()), FaultOf(desc.Left),
                        FaultOf(desc.Right), FaultOfAny(desc.Left.Wheels), FaultOfAny(desc.Right.Wheels),
                        FaultUnless(steers, VehicleFault::Track), FaultOf(desc.Engine), FaultOf(desc.Gears),
                        ShiftSpeedFault(desc.Gears, desc.Engine), LeanFault(desc.MaxLean) });
}

std::string_view DescribeVehicleFault(VehicleFault fault)
{
    static constexpr std::string_view kText[] = {
        "Nothing is wrong with it.",
        "It needs at least one wheel and has room for eight.",
        "A wheel's place is not a usable one, or the wheel has no size.",
        "A suspension needs a longest length above its shortest, a frequency above zero and damping of zero or more.",
        "A wheel needs inertia, brakes of zero or more, and to steer no further than a quarter turn.",
        "A tyre's grip has to peak at some slip and slide at a larger one, and be zero or more.",
        "The engine's speeds, inertia or torque are not usable numbers.",
        "It needs at least one gear each way, ratios above zero, a clutch, and times of zero or more.",
        "It has to shift down at a lower engine speed than it shifts up at, and up below the engine's fastest.",
        "The engine has to drive at least one wheel, each through one differential, with usable ratios and shares.",
        "A track needs wheels, one of them driven, with a usable ratio, inertia, brakes, grip and turning speeds.",
        "It has to be let lean by more than nothing and at most half a turn.",
        "It needs a collider and a dynamic rigid body that carries no other vehicle.",
        "It names no vehicle definition that loaded.",
    };
    static_assert(std::size(kText) == static_cast<std::size_t>(VehicleFault::Definition) + 1, "a sentence for every fault");
    return kText[static_cast<std::size_t>(fault)];
}
