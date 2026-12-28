#include "vocabulary/GameVocabulary.h"

#include <app/Game.h>
#include <world/ComponentRegistrar.h>

std::function<void(World&)> GameVocabularyOf(Game* module)
{
    if (module == nullptr)
        return {};
    return [module](World& world) {
        ComponentRegistrar components(world);
        module->OnRegisterComponents(components);
        module->OnRegisterVocabulary(world);
    };
}
