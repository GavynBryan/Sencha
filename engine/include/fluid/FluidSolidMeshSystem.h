#pragma once

#include <physics/FluidSolidChanges.h>

class StaticMeshCache;
struct PresentationUpdateContext;

// Draws what is solid of a fluid's surface: gives each FluidSolidTile that carries a StaticMesh the slab its corners
// make, in place of the mesh it was authored with. Only a machine that presents runs it.
// docs/physics/fluid-volumes.md, "Solid patches".
class FluidSolidMeshSystem
{
public:
    explicit FluidSolidMeshSystem(StaticMeshCache& meshes) : Meshes(&meshes) {}

    void PresentationUpdate(PresentationUpdateContext& ctx);

private:
    StaticMeshCache* Meshes;
    FluidSolidChanges Tiles;
};
