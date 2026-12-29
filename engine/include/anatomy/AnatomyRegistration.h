#pragma once

#include <anatomy/PosedHitBody.h>
#include <anatomy/PosedLimbs.h>
#include <world/ComponentRegistrar.h>

using AnatomyComponents = ComponentSet<PosedHitBody, PosedLimbs>;

inline void RegisterAnatomyComponents(ComponentRegistrar& registrar)
{
    registrar.AddAll<AnatomyComponents>();
}
