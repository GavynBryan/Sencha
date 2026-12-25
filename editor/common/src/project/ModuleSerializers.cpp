#include "project/ModuleSerializers.h"

#include <app/Game.h>
#include <world/ComponentRegistrar.h>

LentComponentSerializers LendModuleSerializers(Game& module, ComponentSerializerRegistry& registry)
{
    // No World and no session here: a component that only replicates simply has nowhere to go.
    ComponentRegistrar registrar(nullptr, &registry, nullptr);
    module.OnRegisterComponents(registrar);
    return { registry, registrar.AddedSerializers() };
}
