#pragma once

#include <presentation/PresentationOwner.h>
#include <render/post/PostEffectCatalog.h>

class ConsoleRegistry;
class PhysicsWorld;
struct PresentationUpdateContext;

// Holds "sencha.submerged" with the look of the fluid the presented eye is in, and lets go when it
// comes out. Docs: docs/physics/fluid-volumes.md.
class FluidViewSystem
{
public:
    FluidViewSystem(const PhysicsWorld& physics, const PostEffectCatalog& effects, const ConsoleRegistry& console);

    void PresentationUpdate(PresentationUpdateContext& ctx);

private:
    const PhysicsWorld* Physics;
    const ConsoleRegistry* Console;
    PostEffectId Effect;
    PresentationWriterId Writer;
};
