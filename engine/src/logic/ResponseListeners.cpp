#include <logic/ResponseListeners.h>

#include <ecs/World.h>
#include <logic/ResponseSet.h>
#include <logic/Responses.h>

#include <algorithm>

namespace
{
// `sets` in the order interned, so a set already read for this key is the last one in.
void AddOnce(std::vector<ResponseSetKey>& sets, ResponseSetKey set)
{
    if (sets.empty() || sets.back() != set)
        sets.push_back(set);
}
}

void ResponseListeners::Add(EntityId listener, ResponseSetKey set)
{
    BySet[set].push_back(listener);
}

void ResponseListeners::Remove(EntityId listener, ResponseSetKey set)
{
    const auto listed = BySet.find(set);
    if (listed == BySet.end())
        return;
    std::vector<EntityId>& entities = listed->second;
    const auto found = std::ranges::find(entities, listener);
    if (found == entities.end())
        return;
    *found = entities.back();
    entities.pop_back();
    if (entities.empty())
        BySet.erase(listed);
}

void ResponseListeners::Refresh(ResponseSetStore& sets, const World& world)
{
    const std::span<const ResponseSetKey> listening = sets.ListeningElsewhere();
    if (listening.size() == SetsRead && ReadAgainst == sets.CompilesAgainst())
        return;
    Anywhere.clear();
    AtPlace.clear();
    InSlots.clear();
    for (const ResponseSetKey key : listening)
    {
        const ResponseSetView set = sets.Resolve(key, world);
        for (std::size_t i = 0; i < set.Bindings.size(); ++i)
        {
            if (const AuthoredEventId event = set.Compiled[i].Event; event.IsValid())
                Hear(event, set.Bindings[i], key);
        }
    }
    SetsRead = listening.size();
    ReadAgainst = sets.CompilesAgainst();
}

void ResponseListeners::Hear(AuthoredEventId event, const ResponseBindingDesc& binding, ResponseSetKey set)
{
    switch (binding.From)
    {
    case ResponseHearing::Self: break;
    case ResponseHearing::Entity: AddOnce(AtPlace[EventAtPlace{ event, binding.FromEntity }], set); break;
    case ResponseHearing::Slot: InSlots.insert(event); break;
    case ResponseHearing::Anywhere: AddOnce(Anywhere[event], set); break;
    }
}

void ResponseListeners::Append(const std::vector<ResponseSetKey>& sets, std::vector<EntityId>& out) const
{
    for (const ResponseSetKey set : sets)
        if (const auto listed = BySet.find(set); listed != BySet.end())
            out.insert(out.end(), listed->second.begin(), listed->second.end());
}

void ResponseListeners::CollectAnywhere(AuthoredEventId event, std::vector<EntityId>& out) const
{
    if (const auto found = Anywhere.find(event); found != Anywhere.end())
        Append(found->second, out);
}

void ResponseListeners::CollectAt(AuthoredEventId event, PersistentEntityId place, std::vector<EntityId>& out) const
{
    if (const auto found = AtPlace.find(EventAtPlace{ event, place }); found != AtPlace.end())
        Append(found->second, out);
}

void ComponentTraits<Responses>::OnAdd(Responses& responses, World& world, EntityId entity)
{
    if (ResponseDefinitions* definitions = world.TryGetResource<ResponseDefinitions>())
        definitions->StartAnswering(entity, responses.Set);
}

void ComponentTraits<Responses>::OnRemove(const Responses& responses, World& world, EntityId entity)
{
    if (ResponseDefinitions* definitions = world.TryGetResource<ResponseDefinitions>())
        definitions->StopAnswering(entity, responses.Set);
}
