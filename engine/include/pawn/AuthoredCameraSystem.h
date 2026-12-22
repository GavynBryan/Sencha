#pragma once

#include <ecs/EntityId.h>

class Engine;
class Logger;
class SystemOrder;
struct ZoneResidencyContext;

//=============================================================================
// AuthoredCameraSystem
//
// The level says where the camera is. When the play zone arrives, the first
// camera authored in it becomes the active one, and nothing follows anybody.
// Cutting between several authored cameras as the player moves is the obvious
// next step and deliberately not here.
//=============================================================================
struct AuthoredCameraSystem
{
    Engine* Owner = nullptr;
    Logger* Log = nullptr;

    static void Order(SystemOrder& order);
    void ZoneResidency(ZoneResidencyContext& ctx);
};
