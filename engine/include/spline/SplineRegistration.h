#pragma once

#include <spline/Spline.h>
#include <spline/SplineFollower.h>
#include <spline/SplineSerializer.h>
#include <spline/SplineStops.h>
#include <spline/SplineStopsSerializer.h>
#include <world/ComponentRegistrar.h>

using SplineComponents = ComponentSet<Spline, SplineStops, SplineFollower>;

inline void RegisterSplineComponents(ComponentRegistrar& registrar)
{
    registrar.AddAll<SplineComponents>();
    registrar.AddSerializer(MakeSplineSerializer());
    registrar.AddSerializer(MakeSplineStopsSerializer());
}

void RegisterSplineRelocation(World& world);
