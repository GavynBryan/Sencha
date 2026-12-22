#include <audio/AudioSourceComponent.h>

#include <audio/AudioSourceRuntime.h>
#include <audio/SoundPlayer.h>
#include <ecs/World.h>

void ComponentTraits<AudioSourceComponent>::OnRemove(
    const AudioSourceComponent& component, World& world, EntityId entity)
{
    auto* runtime = world.TryGetResource<AudioSourceRuntime>();
    if (runtime != nullptr && runtime->Sounds != nullptr)
        runtime->Sounds->Stop(component.Voice);

    SchemaAssetOwnership<AudioSourceComponent>::OnRemove(component, world, entity);
}
