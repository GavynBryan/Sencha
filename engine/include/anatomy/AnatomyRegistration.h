#pragma once

#include <anatomy/PosedHitBody.h>
#include <world/ComponentRegistrar.h>

using AnatomyComponents = ComponentSet<PosedHitBody>;

inline void RegisterAnatomyComponents(ComponentRegistrar& registrar)
{
    registrar.AddAll<AnatomyComponents>();
}
