#pragma once

#include <ecs/ComponentAnnotations.h>

// On the root of a prefab, beside its Collider: what a fluid's surface becomes where `fluid.solidify` names
// the prefab (docs/physics/fluid-volumes.md, "Solid patches"). Never written by the simulation.
struct SENCHA_COMPONENT("sencha.fluid_solid")
       SENCHA_SCHEMA("fluid_solid")
       SENCHA_SCENE_CHUNK("FSLD")
FluidSolid
{
    SENCHA_FIELD("thickness")
    SENCHA_TOOLTIP("Metres from its top to its underside.")
    float Thickness = 0.2f;

    SENCHA_FIELD("rise")
    SENCHA_OPTIONAL
    SENCHA_TOOLTIP("Metres its top stands over the fluid's level.")
    float Rise = 0.0f;

    SENCHA_FIELD("lasts")
    SENCHA_OPTIONAL
    SENCHA_TOOLTIP("Seconds until it is fluid again, shrinking from its edge meanwhile. 0 lasts for good.")
    float Lasts = 0.0f;

    SENCHA_FIELD("unevenness")
    SENCHA_OPTIONAL
    SENCHA_TOOLTIP("Metres its edge falls short of the radius asked for, at most, by another amount at each corner of "
                   "the grid. No more than half the radius.")
    float Unevenness = 0.0f;
};

#if !defined(SENCHA_CODEGEN)
#  include <physics/components/FluidSolid.sencha.h>
#endif
