#pragma once

#include <core/metadata/Field.h>
#include <core/metadata/TypeSchema.h>
#include <ecs/ComponentAnnotations.h>
#include <math/MathSchemas.h>
#include <physics/VehicleTypes.h>

#include <string_view>
#include <tuple>

template <>
struct TypeSchema<SavedVehicleWheel>
{
    static constexpr std::string_view Name = "SavedVehicleWheel";

    static auto Fields()
    {
        const SavedVehicleWheel defaults;
        return std::tuple{
            MakeField("spin", &SavedVehicleWheel::Spin).Default(defaults.Spin),
            MakeField("angle", &SavedVehicleWheel::Angle).Default(defaults.Angle),
            MakeField("suspension_impulse", &SavedVehicleWheel::SuspensionImpulse).Default(defaults.SuspensionImpulse),
            MakeField("stop_impulse", &SavedVehicleWheel::StopImpulse).Default(defaults.StopImpulse),
            MakeField("along_impulse", &SavedVehicleWheel::AlongImpulse).Default(defaults.AlongImpulse),
            MakeField("across_impulse", &SavedVehicleWheel::AcrossImpulse).Default(defaults.AcrossImpulse),
        };
    }
};

template <>
struct TypeSchema<SavedVehicleState>
{
    static constexpr std::string_view Name = "SavedVehicleState";

    static auto Fields()
    {
        const SavedVehicleState defaults;
        return std::tuple{
            MakeField("engine_rpm", &SavedVehicleState::EngineRpm).Default(defaults.EngineRpm),
            MakeField("gear", &SavedVehicleState::Gear).Default(defaults.Gear),
            MakeField("clutch", &SavedVehicleState::Clutch).Default(defaults.Clutch),
            MakeField("shift_seconds_left", &SavedVehicleState::ShiftSecondsLeft).Default(defaults.ShiftSecondsLeft),
            MakeField("clutch_seconds_left", &SavedVehicleState::ClutchSecondsLeft).Default(defaults.ClutchSecondsLeft),
            MakeField("rest_seconds_left", &SavedVehicleState::RestSecondsLeft).Default(defaults.RestSecondsLeft),
            MakeField("impulse_seconds", &SavedVehicleState::ImpulseSeconds).Default(defaults.ImpulseSeconds),
            MakeField("track_spins", &SavedVehicleState::TrackSpins).Default(defaults.TrackSpins),
            MakeField("lean_axis", &SavedVehicleState::LeanAxis).Default(defaults.LeanAxis),
            MakeField("lean_impulse", &SavedVehicleState::LeanImpulse).Default(defaults.LeanImpulse),
            MakeField("wheels", &SavedVehicleState::Wheels).Default(defaults.Wheels),
        };
    }
};

// What a vehicle's next step takes from its last one, kept here after every step so that a save and a
// zone that comes back carry on from it. Written by VehicleBinding.
struct SENCHA_COMPONENT("sencha.physics.vehicle_state")
       SENCHA_SCHEMA("VehicleState")
       SENCHA_SCENE_CHUNK("VSTA")
       SENCHA_SAVED
VehicleState
{
    // Off until it has stepped once: the vehicle then starts from rest.
    SENCHA_FIELD("known") SENCHA_RUNTIME
    bool Known = false;
    SENCHA_FIELD("last") SENCHA_RUNTIME
    SavedVehicleState Last{};

    friend bool operator==(const VehicleState&, const VehicleState&) = default;
};

#if !defined(SENCHA_CODEGEN)
#  include <physics/components/VehicleState.sencha.h>
#endif
