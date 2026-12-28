#include "preview/PreviewWorld.h"

#include <abilities/AbilityKit.h>
#include <app/EngineVocabulary.h>
#include <app/EngineVocabularyBindings.h>
#include <assets/runtime/ContentVocabulary.h>
#include <assets/runtime/RuntimeAssets.h>
#include <authored/WorldVocabulary.h>
#include <movement/MovementRegistration.h>
#include <world/ComponentRegistrar.h>
#include <world/RuntimeComponentSchema.h>

#include <string>
#include <vector>

PreviewWorld::PreviewWorld(RuntimeAssets& assets, const std::function<void(World&)>& vocabulary,
                           double tickRate)
    : Ticks(1.0 / tickRate)
{
    RegisterAbilityKit(Simulated);
    {
        ComponentRegistrar registrar(Simulated);
        RegisterEngineComponents(registrar);
    }
    RegisterMovement(Simulated);
    InstallEveryKitVocabulary(Simulated);
    InstallAuthoredVocabulary(Simulated);
    (void)InstallEngineVocabulary(Simulated);
    if (vocabulary)
        vocabulary(Simulated);
    // What is wrong with other content is that content's own workspace's to say.
    std::vector<std::string> elsewhere;
    DeclareContentVocabulary(assets, Simulated, ContentVocabularyReload::Once, elsewhere);
    Operations = std::make_unique<VerbDispatcher>(*FindVerbRegistry(Simulated));
    Questions = std::make_unique<AuthoredQueryDispatcher>(*FindAuthoredQueryRegistry(Simulated));
}

PreviewWorld::~PreviewWorld() = default;

EngineVocabularyBindings& PreviewWorld::BindEngineOperations()
{
    Bindings = std::make_unique<EngineVocabularyBindings>(Simulated, Ticks, *Operations);
    return *Bindings;
}

void PreviewWorld::AdvanceTo(std::uint64_t tick)
{
    while (Ticks.GetTickIndex() < tick)
        Ticks.EndFixedTick();
}

void PreviewWorld::RunLogic(std::uint64_t tick)
{
    AdvanceTo(tick);
    Operations->ReleaseAbandoned(Simulated, tick);
    Schedule.RunLogic(Simulated, Ticks.BeginFixedTick());
}

void PreviewWorld::RunPhysics()
{
    Schedule.RunPhysics(Simulated, Ticks.BeginFixedTick());
}
