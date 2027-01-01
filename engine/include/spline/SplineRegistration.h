#pragma once

#include <spline/Spline.h>
#include <spline/SplineFollower.h>
#include <spline/SplineSerializer.h>
#include <world/ComponentRegistrar.h>

using SplineComponents = ComponentSet<Spline, SplineFollower>;

inline void RegisterSplineComponents(ComponentRegistrar& registrar)
{
    registrar.AddAll<SplineComponents>();
    registrar.AddSerializer(MakeSplineSerializer());
}

void RegisterSplineRelocation(World& world);
