#include <app/PauseInputSystem.h>

#include <app/BackRouter.h>
#include <app/PauseState.h>
#include <ecs/World.h>
#include <input/InputActionRegistry.h>
#include <input/InputActionState.h>
#include <input/InputContextSet.h>
#include <input/ShellInputActions.h>
#include <runtime/RuntimeFrameLoop.h>

PauseInputSystem::PauseInputSystem(PauseState& pause, BackRouter& router)
    : Pause(&pause)
    , Router(&router)
    , BackAction(InputActionRegistry::IdAt(static_cast<std::size_t>(ShellAction::Back)))
{
}

void PauseInputSystem::PreSimulate(PreSimulateContext& ctx)
{
    if (BackWasPressed(ctx.Entities))
        (void)Router->Dispatch();

    Pause->Apply(ctx.Runtime, ctx.Entities.TryGetResource<InputContextSet>());

    // The frame's ticks were counted out before Back could pause it.
    if (Pause->SuspendsSimulation() && ctx.Runtime.CanRunFixedTickThisFrame())
        ctx.Runtime.CancelFixedTicksThisFrame();
}

bool PauseInputSystem::BackWasPressed(const World& entities) const
{
    const InputActionState* actions = entities.TryGetResource<InputActionState>();
    return actions != nullptr && actions->Frame().Fired(BackAction);
}
