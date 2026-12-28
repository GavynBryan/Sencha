#include "ModuleComponents.h"

#include "document/DocumentSerialization.h"

#include <app/Game.h>

ModuleComponents::ModuleComponents(Game* module)
{
    if (module == nullptr)
        return;
    Serializers = LendModuleSerializers(*module, EditorSceneSerializers());
    SetEditorModuleVocabulary([module](World& world) { module->OnRegisterVocabulary(world); });
}

ModuleComponents::~ModuleComponents()
{
    // Its target is code in the module's image. Documents already built keep
    // the names they were given -- they are values in their own worlds.
    SetEditorModuleVocabulary({});
}
