#pragma once

#include <carry/BodyCarry.h>
#include <world/ComponentRegistrar.h>

using BodyCarryComponents = ComponentSet<BodyCarry>;

inline void RegisterBodyCarryComponents(ComponentRegistrar& registrar)
{
    registrar.AddAll<BodyCarryComponents>();
}
