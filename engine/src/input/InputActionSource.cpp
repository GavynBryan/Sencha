#include <input/InputActionSource.h>

#include <ecs/World.h>

#include <cassert>

InputActionState& InputActionSourceTable::Open(InputActionSourceId source,
                                               std::size_t actionCount)
{
    assert(source != kLocalInputActionSource
           && "source zero is the world's own action state, not a table slot");

    InputActionState& state = Sources[source];
    state.Configure(actionCount);
    return state;
}

InputActionState* InputActionSourceTable::Find(InputActionSourceId source)
{
    const auto it = Sources.find(source);
    return it == Sources.end() ? nullptr : &it->second;
}

const InputActionState* InputActionSourceTable::Find(InputActionSourceId source) const
{
    const auto it = Sources.find(source);
    return it == Sources.end() ? nullptr : &it->second;
}

void InputActionSourceTable::Close(InputActionSourceId source)
{
    Sources.erase(source);
}

InputActionSources::InputActionSources(const World& world)
    : Entities(&world)
    , Local(world.TryGetResource<InputActionState>())
    , Table(world.TryGetResource<InputActionSourceTable>())
{
}

InputActionView InputActionSources::Tick(InputActionSourceId source) const
{
    if (source == kLocalInputActionSource)
        return Local == nullptr ? InputActionView{} : Local->Tick();

    if (Table == nullptr)
        return InputActionView{};
    const InputActionState* state = Table->Find(source);
    return state == nullptr ? InputActionView{} : state->Tick();
}

InputActionView InputActionSources::TickFor(EntityId entity) const
{
    if (Entities == nullptr)
        return InputActionView{};

    // Probed per entity rather than read off the chunk, because most entities
    // carry no reference at all and the ones that do are counted in players.
    // Work here is proportional to what a pass already decided to steer.
    //
    // No reference is no input. The keyboard at this machine is a source like
    // any other and is assigned like any other; a body nobody is driving must
    // not fall back to it, or releasing a body hands it to whoever is sitting
    // here.
    if (Entities->IsRegistered<InputActionSourceRef>())
    {
        if (const InputActionSourceRef* ref =
                Entities->TryGet<InputActionSourceRef>(entity))
        {
            return Tick(ref->Source);
        }
    }
    return InputActionView{};
}

void AssignInputSource(World& world, EntityId body, InputActionSourceId source)
{
    if (!world.IsRegistered<InputActionSourceRef>())
        return;
    if (InputActionSourceRef* ref = world.TryGet<InputActionSourceRef>(body))
        ref->Source = source;
    else
        world.AddComponent<InputActionSourceRef>(body, InputActionSourceRef{ .Source = source });
}

void ReleaseInputSource(World& world, EntityId body)
{
    if (body.IsValid() && world.IsAlive(body) && world.IsRegistered<InputActionSourceRef>()
        && world.HasComponent<InputActionSourceRef>(body))
        world.RemoveComponent<InputActionSourceRef>(body);
}
