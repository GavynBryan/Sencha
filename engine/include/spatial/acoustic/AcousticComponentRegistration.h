#pragma once

#include <spatial/acoustic/SoundBlocker.h>
#include <world/ComponentRegistrar.h>
#include <world/ComponentSet.h>

using AcousticComponents = ComponentSet<SoundBlocker>;

inline void RegisterAcousticComponents(ComponentRegistrar& registrar)
{
    registrar.AddAll<AcousticComponents>();
}
