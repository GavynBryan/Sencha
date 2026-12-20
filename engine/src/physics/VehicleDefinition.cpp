#include <physics/VehicleDefinition.h>

#include <core/metadata/DataSchemaFields.h>
#include <math/Angle.h>
#include <physics/VehicleFaults.h>

#include <format>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace
{
enum class Written
{
    AsKept,
    InDegrees,
};

// A number of a description, as data spells it and as an editor shows it.
template <typename Part>
struct Number
{
    const char* Key;
    const char* Label;
    const char* Summary;
    const char* Units;
    float Part::*Member;
    Written As = Written::AsKept;
};

struct AxlePlace
{
    float Forward = 0.0f;
    float Height = 0.0f;
    float Spacing = 0.0f;
};

constexpr Number<AxlePlace> kAxlePlace[] = {
    { "forward", "Forward",
      "From the chassis's origin to the axle, along the way the vehicle goes.",
      "m", &AxlePlace::Forward },
    { "height", "Height",
      "From the chassis's origin to the top of the suspension, which hangs down from there.",
      "m", &AxlePlace::Height },
    { "spacing", "Spacing",
      "Between its left wheel and its right one. Zero is one wheel in the middle.",
      "m", &AxlePlace::Spacing },
};
constexpr Number<AxlePlace> kTrackPlace[] = {
    { "height", "Height",
      "From the chassis's origin to the top of the suspension, which hangs down from there.",
      "m", &AxlePlace::Height },
    { "spacing", "Spacing", "Between the middles of the two tracks.", "m", &AxlePlace::Spacing },
};

constexpr Number<VehicleWheelMount> kMount[] = {
    { "radius", "Radius", "", "m", &VehicleWheelMount::Radius },
    { "width", "Width", "", "m", &VehicleWheelMount::Width },
};
constexpr Number<VehicleSuspension> kSuspension[] = {
    { "min_length", "Shortest",
      "From its top to the axle, pushed up as far as it goes.",
      "m", &VehicleSuspension::MinLength },
    { "max_length", "Longest", "From its top to the axle, hanging free.", "m", &VehicleSuspension::MaxLength },
    { "frequency", "Frequency",
      "How fast the chassis bounces on it, whatever it weighs. Higher is stiffer.",
      "Hz", &VehicleSuspension::FrequencyHz },
    { "damping", "Damping", "1 settles without a bounce.", "", &VehicleSuspension::DampingRatio },
};
constexpr Number<VehicleWheelDesc> kWheel[] = {
    { "steer", "Steering",
      "How far its wheels turn at full steering. Below zero turns them the other way, as for rear "
      "wheels that steer.",
      "deg", &VehicleWheelDesc::MaxSteer, Written::InDegrees },
    { "brake", "Brake", "The most the brake holds each wheel with.", "N m", &VehicleWheelDesc::MaxBrakeTorque },
    { "handbrake", "Handbrake",
      "The most the handbrake holds each wheel with.",
      "N m", &VehicleWheelDesc::MaxHandbrakeTorque },
    { "inertia", "Wheel inertia", "How hard each wheel is to spin up.", "kg m2", &VehicleWheelDesc::Inertia },
};
constexpr Number<TyreGrip> kGripAlong[] = {
    { "peak_slip", "Peak slip",
      "How much faster the tyre turns than the ground passes where it grips best, as a share.",
      "", &TyreGrip::PeakSlip },
    { "peak", "Peak", "Friction where it grips best.", "", &TyreGrip::Peak },
    { "sliding_slip", "Sliding slip", "From this share on it slides.", "", &TyreGrip::SlidingSlip },
    { "sliding", "Sliding", "Friction once it slides.", "", &TyreGrip::Sliding },
};
constexpr Number<TyreGrip> kGripAcross[] = {
    { "peak_slip", "Peak slip",
      "The angle between where the wheel points and where it goes at which it grips best.",
      "deg", &TyreGrip::PeakSlip, Written::InDegrees },
    { "peak", "Peak", "Friction where it grips best.", "", &TyreGrip::Peak },
    { "sliding_slip", "Sliding slip",
      "From this angle on it slides.",
      "deg", &TyreGrip::SlidingSlip, Written::InDegrees },
    { "sliding", "Sliding", "Friction once it slides.", "", &TyreGrip::Sliding },
};
constexpr Number<VehicleDifferentialDesc> kDrive[] = {
    { "ratio", "Ratio", "Turns of the gears to one of the wheels.", "", &VehicleDifferentialDesc::Ratio },
    { "torque_share", "Torque share",
      "Of the engine's torque, against the other driven axles' shares.",
      "", &VehicleDifferentialDesc::TorqueShare },
    { "right_share", "Right share",
      "Of its torque, what the right wheel takes.",
      "", &VehicleDifferentialDesc::RightShare },
    { "max_slip_ratio", "Slip limit",
      "How many times faster one of its wheels turns before the slower is given everything. A "
      "large number never does.",
      "", &VehicleDifferentialDesc::MaxSlipRatio },
};

constexpr Number<VehicleEngineDesc> kEngine[] = {
    { "max_torque", "Torque", "The most it turns with.", "N m", &VehicleEngineDesc::MaxTorque },
    { "min_rpm", "Idle speed", "", "rpm", &VehicleEngineDesc::MinRpm },
    { "max_rpm", "Fastest speed", "", "rpm", &VehicleEngineDesc::MaxRpm },
    { "inertia", "Inertia", "How slowly it gains and loses speed.", "kg m2", &VehicleEngineDesc::Inertia },
    { "torque_at_rest", "Torque at rest",
      "The share of its torque it has at no speed.",
      "", &VehicleEngineDesc::TorqueAtRest },
    { "torque_peak", "Torque peak",
      "The share of its fastest speed at which it has all its torque.",
      "", &VehicleEngineDesc::TorquePeak },
    { "torque_at_max", "Torque at fastest",
      "The share of its torque it has at its fastest.",
      "", &VehicleEngineDesc::TorqueAtMax },
};
constexpr Number<VehicleGearsDesc> kGears[] = {
    { "shift_up", "Shift up at", "The engine's speed for the next gear up.", "rpm", &VehicleGearsDesc::ShiftUpRpm },
    { "shift_down", "Shift down at",
      "The engine's speed for the next gear down.",
      "rpm", &VehicleGearsDesc::ShiftDownRpm },
    { "shift_seconds", "Shift time", "With no drive while it changes gear.", "s", &VehicleGearsDesc::ShiftSeconds },
    { "clutch_seconds", "Clutch time",
      "After that, until all the drive is back.",
      "s", &VehicleGearsDesc::ClutchSeconds },
    { "rest_seconds", "Rest", "After that, before it may change again.", "s", &VehicleGearsDesc::RestSeconds },
    { "clutch_strength", "Clutch strength",
      "How hard the clutch pulls the engine and the wheels to one speed.",
      "", &VehicleGearsDesc::ClutchStrength },
};
constexpr Number<VehicleTrackDesc> kTrack[] = {
    { "ratio", "Ratio", "Turns of the gears to one of the driven wheel.", "", &VehicleTrackDesc::Ratio },
    { "brake", "Brake", "The most the brake holds each track with.", "N m", &VehicleTrackDesc::MaxBrakeTorque },
    { "inertia", "Inertia",
      "How hard each track is to set going, with all its wheels.",
      "kg m2", &VehicleTrackDesc::Inertia },
    { "grip_along", "Grip along", "Friction the way the track runs.", "", &VehicleTrackDesc::GripAlong },
    { "grip_across", "Grip across",
      "Friction sideways, which a turn has to overcome.",
      "", &VehicleTrackDesc::GripAcross },
};

constexpr Number<WheeledVehicleDesc> kWheeled[] = {
    { "max_slip_ratio", "Slip limit",
      "How many times faster one driven axle turns than another before the slower is given "
      "everything. A large number never does.",
      "", &WheeledVehicleDesc::MaxSlipRatio },
    { "max_lean", "Lean limit",
      "How far it may lean from upright. 180 is no limit, and it can roll over.",
      "deg", &WheeledVehicleDesc::MaxLean, Written::InDegrees },
};
constexpr Number<TrackedVehicleDesc> kTracked[] = {
    { "inner_track_speed", "Inner track speed",
      "Of the track on the inside of a turn at full steering, as a share of the outer one's.",
      "", &TrackedVehicleDesc::InnerTrackSpeed },
    { "pivot_speed", "Turn on the spot",
      "How fast it turns standing, at full steering, each second.",
      "deg", &TrackedVehicleDesc::PivotSpeed, Written::InDegrees },
    { "max_lean", "Lean limit",
      "How far it may lean from upright. 180 is no limit, and it can roll over.",
      "deg", &TrackedVehicleDesc::MaxLean, Written::InDegrees },
};

using Fields = std::vector<DataFieldSchema>;

// Every number has the default of the description it is part of.
template <typename Part, std::size_t Count>
Fields FieldsOf(const Number<Part> (&numbers)[Count], const Part& defaults)
{
    Fields fields;
    for (const Number<Part>& number : numbers)
    {
        DataFieldSchema& field = fields.emplace_back(
            DataField::Field(number.Key, DataFieldKind::Float, number.Label, number.Summary, false));
        const float kept = defaults.*number.Member;
        field.Default = static_cast<double>(number.As == Written::InDegrees ? ToDegrees(kept) : kept);
        field.Units = number.Units;
    }
    return fields;
}

// What `data` leaves out stays as it is in `part`.
template <typename Part, std::size_t Count>
void ReadNumbers(const JsonValue* data, const Number<Part> (&numbers)[Count], Part& part)
{
    if (data == nullptr)
        return;
    for (const Number<Part>& number : numbers)
        if (const JsonValue* value = data->Find(number.Key))
        {
            const float written = static_cast<float>(value->AsNumber());
            part.*number.Member = number.As == Written::InDegrees ? ToRadians(written) : written;
        }
}

Fields Joined(std::initializer_list<Fields> parts)
{
    Fields all;
    for (const Fields& part : parts)
        all.insert(all.end(), part.begin(), part.end());
    return all;
}

Fields Needed(Fields fields)
{
    for (DataFieldSchema& field : fields)
    {
        field.Required = true;
        field.Default = {};
    }
    return fields;
}

DataFieldSchema Part(const char* key, const char* label, const char* summary, Fields members, bool required = false)
{
    return DataField::Record(key, label, summary, std::move(members), required);
}

DataFieldSchema SuspensionField()
{
    return Part("suspension", "Suspension", "", FieldsOf(kSuspension, VehicleSuspension{}));
}

DataFieldSchema EngineField(const VehicleEngineDesc& defaults)
{
    return Part("engine", "Engine", "", FieldsOf(kEngine, defaults));
}

DataFieldSchema RatiosField(const char* key, const char* label, const std::vector<float>& defaults)
{
    std::string summary = "Turns of the engine to one of what it drives, lowest gear first. Left out:";
    for (const float ratio : defaults)
        summary += std::format(" {}", ratio);
    return DataField::ArrayOf(key, label, std::move(summary),
                              DataField::Field({}, DataFieldKind::Float, "Ratio", {}));
}

DataFieldSchema GearsField(const VehicleGearsDesc& defaults)
{
    return Part("gears", "Gears", "It changes gear by itself.",
                Joined({ { RatiosField("forward", "Forward", defaults.Forward),
                           RatiosField("reverse", "Reverse", defaults.Reverse) },
                         FieldsOf(kGears, defaults) }));
}

DataFieldSchema AxleField()
{
    const VehicleWheelDesc wheel;
    Fields parts{
        Part("drive", "Drive", "Turned by the engine, with the same torque on both wheels unless said.",
             FieldsOf(kDrive, VehicleDifferentialDesc{})),
        SuspensionField(),
        Part("grip_along", "Grip along", "The tyre's friction the way it rolls.", FieldsOf(kGripAlong, wheel.Along)),
        Part("grip_across", "Grip across", "The tyre's friction sideways.", FieldsOf(kGripAcross, wheel.Across)),
    };
    return Part("axle", "Axle", "",
                Joined({ Needed(FieldsOf(kAxlePlace, AxlePlace{})), FieldsOf(kMount, wheel.Mount),
                         FieldsOf(kWheel, wheel), std::move(parts) }));
}

DataFieldSchema AxlesField()
{
    DataFieldSchema axles = DataField::ArrayOf("axles", "Axles",
                                               "Front to back. The wheels are numbered in this order from 0, the left "
                                               "one of an axle before its right one.",
                                               AxleField(), true);
    axles.Editor.Widget = "cards";
    axles.MaxElements = kMaxVehicleWheels;
    return axles;
}

DataFieldSchema TracksField()
{
    const VehicleTrackDesc track;
    DataFieldSchema wheels = DataField::ArrayOf("wheels", "Wheels",
                                                "How far forward of the chassis's origin each wheel of one track is, "
                                                "front to back. The left track's wheels are numbered from 0, and the "
                                                "right one's after them.",
                                                DataField::Field({}, DataFieldKind::Float, "Forward", {}), true);
    wheels.MaxElements = kMaxVehicleWheels / 2;
    DataFieldSchema driven = DataField::Field("driven_wheel", DataFieldKind::Int, "Driven wheel",
                                              "Which of each track's wheels turns it, from 0.", false);
    driven.Default = std::int64_t{ track.DrivenWheel };
    driven.Numeric.Minimum = 0.0;
    driven.Numeric.Maximum = kMaxVehicleWheels / 2 - 1;
    return Part("tracks", "Tracks", "Two alike, on the left and the right.",
                Joined({ Needed(FieldsOf(kTrackPlace, AxlePlace{})), { std::move(wheels), std::move(driven) },
                         FieldsOf(kMount, VehicleWheelMount{}), { SuspensionField() }, FieldsOf(kTrack, track) }),
                true);
}

DataSchema MakeSchema()
{
    const WheeledVehicleDesc wheeled;
    const TrackedVehicleDesc tracked;
    DataSchema schema;
    schema.TypeName = std::string(kVehicleDefinitionType);
    schema.DisplayName = "Vehicle";
    schema.Description = "What a vehicle drives on and how it handles: wheels or tracks, one of the two.";
    schema.Root.Kind = DataFieldKind::Record;
    schema.Root.Children = {
        Part("wheeled", "Wheeled", "A car, a lorry or a motorcycle.",
             Joined({ { AxlesField(), EngineField(wheeled.Engine), GearsField(wheeled.Gears) },
                      FieldsOf(kWheeled, wheeled) })),
        Part("tracked", "Tracked", "A tank.",
             Joined({ { TracksField(), EngineField(tracked.Engine), GearsField(tracked.Gears) },
                      FieldsOf(kTracked, tracked) })),
    };
    return schema;
}

Vec3d PlaceAt(const AxlePlace& place, float side)
{
    return Vec3d::Forward() * place.Forward + Vec3d::Up() * place.Height + Vec3d::Right() * (side * place.Spacing);
}

VehicleWheelMount ReadMount(const JsonValue& data)
{
    VehicleWheelMount mount;
    ReadNumbers(&data, kMount, mount);
    ReadNumbers(data.Find("suspension"), kSuspension, mount.Suspension);
    return mount;
}

void ReadRatios(const JsonValue& gears, const char* key, std::vector<float>& out)
{
    const JsonValue* ratios = gears.Find(key);
    if (ratios == nullptr)
        return;
    out.clear();
    for (const JsonValue& ratio : ratios->AsArray())
        out.push_back(static_cast<float>(ratio.AsNumber()));
}

void ReadEngineAndGears(const JsonValue& data, VehicleEngineDesc& engine, VehicleGearsDesc& gears)
{
    ReadNumbers(data.Find("engine"), kEngine, engine);
    const JsonValue* written = data.Find("gears");
    if (written == nullptr)
        return;
    ReadNumbers(written, kGears, gears);
    ReadRatios(*written, "forward", gears.Forward);
    ReadRatios(*written, "reverse", gears.Reverse);
}

void ReadAxle(const JsonValue& data, WheeledVehicleDesc& out)
{
    AxlePlace place;
    ReadNumbers(&data, kAxlePlace, place);
    VehicleWheelDesc wheel;
    wheel.Mount = ReadMount(data);
    ReadNumbers(&data, kWheel, wheel);
    ReadNumbers(data.Find("grip_along"), kGripAlong, wheel.Along);
    ReadNumbers(data.Find("grip_across"), kGripAcross, wheel.Across);

    const auto left = static_cast<std::uint32_t>(out.Wheels.size());
    const bool isPair = place.Spacing != 0.0f;
    wheel.Mount.Position = PlaceAt(place, isPair ? -0.5f : 0.0f);
    out.Wheels.push_back(wheel);
    if (isPair)
    {
        wheel.Mount.Position = PlaceAt(place, 0.5f);
        out.Wheels.push_back(wheel);
    }
    if (const JsonValue* drive = data.Find("drive"))
    {
        VehicleDifferentialDesc differential{ .LeftWheel = left };
        if (isPair)
            differential.RightWheel = left + 1;
        ReadNumbers(drive, kDrive, differential);
        out.Differentials.push_back(differential);
    }
}

WheeledVehicleDesc ReadWheeled(const JsonValue& data)
{
    WheeledVehicleDesc desc;
    ReadNumbers(&data, kWheeled, desc);
    ReadEngineAndGears(data, desc.Engine, desc.Gears);
    for (const JsonValue& axle : data.Find("axles")->AsArray())
        ReadAxle(axle, desc);
    return desc;
}

TrackedVehicleDesc ReadTracked(const JsonValue& data)
{
    TrackedVehicleDesc desc;
    ReadNumbers(&data, kTracked, desc);
    ReadEngineAndGears(data, desc.Engine, desc.Gears);
    const JsonValue& tracks = *data.Find("tracks");
    AxlePlace place;
    ReadNumbers(&tracks, kTrackPlace, place);
    VehicleTrackDesc track;
    ReadNumbers(&tracks, kTrack, track);
    track.DrivenWheel = static_cast<std::uint32_t>(tracks.NumberOr("driven_wheel", track.DrivenWheel));
    desc.Left = desc.Right = track;
    VehicleWheelMount mount = ReadMount(tracks);
    for (const JsonValue& forward : tracks.Find("wheels")->AsArray())
    {
        place.Forward = static_cast<float>(forward.AsNumber());
        mount.Position = PlaceAt(place, -0.5f);
        desc.Left.Wheels.push_back(mount);
        mount.Position = PlaceAt(place, 0.5f);
        desc.Right.Wheels.push_back(mount);
    }
    return desc;
}
} // namespace

const DataSchema& VehicleDefinitionSchema()
{
    static const DataSchema schema = MakeSchema();
    return schema;
}

DataAssetCompileResult CompileVehicleDefinition(const JsonValue& data)
{
    std::vector<DataValidationError> errors;
    if (!ValidateDataAgainstSchema(data, VehicleDefinitionSchema(), errors))
        return { {}, {}, FormatDataValidationErrors(errors) };
    const JsonValue* wheeled = data.Find("wheeled");
    const JsonValue* tracked = data.Find("tracked");
    if ((wheeled == nullptr) == (tracked == nullptr))
        return { {}, {}, "$.data It has either 'wheeled' or 'tracked'." };

    auto definition = std::make_shared<VehicleDefinition>();
    if (wheeled != nullptr)
        definition->Description = ReadWheeled(*wheeled);
    else
        definition->Description = ReadTracked(*tracked);
    const VehicleFault fault = std::visit([](const auto& desc) { return FaultOf(desc); }, definition->Description);
    if (fault != VehicleFault::None)
        return { {}, {}, std::string(DescribeVehicleFault(fault)) };
    return { std::move(definition), {}, {} };
}

void RegisterVehicleDefinitionData(DataAssetTypeRegistry& types, DataSchemaRegistry& schemas)
{
    if (!types.Register({ std::string(kVehicleDefinitionType), 1, CompileVehicleDefinition }))
        return;
    if (!schemas.Register(VehicleDefinitionSchema()))
        (void)types.Unregister(kVehicleDefinitionType);
}
