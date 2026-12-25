#pragma once

#include <authored/AuthoredEventId.h>
#include <authored/BindingDependencyStamp.h>
#include <core/identity/Id.h>
#include <ecs/EntityId.h>
#include <logic/ResponseSetKey.h>

#include <cstddef>
#include <functional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class ResponseSetStore;
struct ResponseBindingDesc;
class World;

// The entities whose bindings answer an event somewhere other than at
// themselves, found by that event and place. An entity's own bindings need no
// index: the event is announced at it.
class ResponseListeners
{
public:
    void Add(EntityId listener, ResponseSetKey set);
    void Remove(EntityId listener, ResponseSetKey set);

    // Reads which sets listen for what, when a set was interned or the event
    // catalog moved since. Cheap otherwise.
    void Refresh(ResponseSetStore& sets, const World& world);

    // Both append, in no order, and an entity both find is there twice.
    void CollectAnywhere(AuthoredEventId event, std::vector<EntityId>& out) const;
    void CollectAt(AuthoredEventId event, PersistentEntityId place, std::vector<EntityId>& out) const;
    // Whether any binding listens for it at what is in a slot; EntitySlotStore says whose.
    [[nodiscard]] bool HearsInSlots(AuthoredEventId event) const { return InSlots.contains(event); }
    // Whether any binding listens at another entity.
    [[nodiscard]] bool NamesPlaces() const { return !AtPlace.empty() || !InSlots.empty(); }

private:
    struct EventAtPlace
    {
        AuthoredEventId Event;
        PersistentEntityId Place;
        friend bool operator==(const EventAtPlace&, const EventAtPlace&) = default;
    };

    struct EventAtPlaceHash
    {
        std::size_t operator()(const EventAtPlace& key) const noexcept
        {
            return std::hash<PersistentEntityId>{}(key.Place) * 31u ^ key.Event.Value;
        }
    };

    void Hear(AuthoredEventId event, const ResponseBindingDesc& binding, ResponseSetKey set);
    void Append(const std::vector<ResponseSetKey>& sets, std::vector<EntityId>& out) const;

    std::unordered_map<ResponseSetKey, std::vector<EntityId>> BySet;
    std::unordered_map<AuthoredEventId, std::vector<ResponseSetKey>> Anywhere;
    std::unordered_map<EventAtPlace, std::vector<ResponseSetKey>, EventAtPlaceHash> AtPlace;
    std::unordered_set<AuthoredEventId> InSlots;
    CatalogStamp ReadAgainst;
    std::size_t SetsRead = 0;
};
