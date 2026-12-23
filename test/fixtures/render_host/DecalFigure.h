#pragma once

#include <ecs/EntityId.h>
#include <ecs/World.h>
#include <world/RuntimeWorld.h>

#include <string>
#include <vector>

class Engine;
struct FrameUpdateContext;

// The decal goldens' figures: pictures pressed onto the walls of the level they are built for, once it
// is resident. What each shows is written in docs/renderer/decals.md, "Golden figures".
struct DecalFigure
{
    std::string Name;
    bool Placed = false;
    std::vector<EntityId> Entities;
};

struct DecalFigureSystem
{
    DecalFigureSystem(Engine& engine, DecalFigure& figure);

    void FrameUpdate(FrameUpdateContext& ctx);

private:
    void PlaceFigure(World& world, StoragePartitionId partition);

    Engine* EnginePtr;
    DecalFigure& Figure;
};
