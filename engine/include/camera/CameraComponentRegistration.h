#pragma once

#include <camera/CameraBob.h>
#include <camera/CameraClearance.h>
#include <camera/CameraExclusion.h>
#include <camera/CameraSubject.h>
#include <camera/CameraTilt.h>
#include <components/CameraComponent.h>
#include <world/ComponentRegistrar.h>

// The authored camera an entity carries, what a camera in use leaves out of
// its picture, whose view it presents, how that view bobs and tilts, and what
// it is held clear of.
using CameraComponents =
    ComponentSet<CameraComponent, CameraExclusion, CameraSubject, CameraBob, CameraTilt, CameraClearance>;

inline void RegisterCameraComponents(ComponentRegistrar& registrar)
{
    registrar.AddAll<CameraComponents>();
}

void RegisterCameraRelocation(World& world);
