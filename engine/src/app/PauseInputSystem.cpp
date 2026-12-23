#include <app/PauseInputSystem.h>

#include <app/BackRouter.h>
#include <app/PauseState.h>
#include <ecs/World.h>
#include <input/InputContextSet.h>
#include <input/ShellInputActions.h>
#include <runtime/RuntimeFrameLoop.h>

PauseInputSystem::PauseInputSystem(PauseState& pause, BackRouter& router)
    : Pause(&pause)
    , Router(&router)
{
}

void PauseInputSystem::PreSimulate(PreSimulateContext& ctx)
{
    if (ShellActionFired(ctx.Entities, ShellAction::Back))
        (void)Router->Dispatch();

    Pause->Apply(ctx.Runtime, ctx.Entities.TryGetResource<InputContextSet>());

    // The frame's ticks were counted out before Back could pause it.
    if (Pause->SuspendsSimulation() && ctx.Runtime.CanRunFixedTickThisFrame())
        ctx.Runtime.CancelFixedTicksThisFrame();
}
