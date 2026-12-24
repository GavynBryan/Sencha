#pragma once

#include <spatial/acoustic/AcousticEdge.h>
#include <spatial/acoustic/AcousticRoom.h>
#include <spatial/acoustic/SoundBlocker.h>
#include <world/ComponentRegistrar.h>
#include <world/ComponentSet.h>

using AcousticComponents = ComponentSet<SoundBlocker, AcousticRoom, AcousticEdge>;

inline void RegisterAcousticComponents(ComponentRegistrar& registrar)
{
    registrar.AddAll<AcousticComponents>();
}
