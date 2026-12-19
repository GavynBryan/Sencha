#pragma once

#include <presentation/PresentationOwner.h>
#include <render/post/PostEffectCatalog.h>

class ConsoleRegistry;
class PhysicsWorld;
struct PresentationUpdateContext;

// Gives the presented view the look of the fluid its eye is in, as a contribution to
// "sencha.submerged", and takes it away when the eye comes out. The eye is the one the frame is
// drawn from, carried through a link and held clear of a surface. Docs: docs/physics/fluid-volumes.md.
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
