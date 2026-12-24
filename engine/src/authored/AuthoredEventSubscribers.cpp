#include <authored/AuthoredEventSubscribers.h>

#include <authored/AuthoredEventRegistry.h>

#include <algorithm>

namespace
{
[[nodiscard]] bool Hears(const AuthoredEventSubscribers::Subscriber& subscriber, const AuthoredEventAddress& at,
                         std::uint64_t lastSerial)
{
    return subscriber.Live && subscriber.Serial <= lastSerial && subscriber.Contract == at.Contract;
}

[[nodiscard]] AuthoredEventDelivery DeliveryOf(const AuthoredOccurrence& occurrence, std::uint64_t tick)
{
    return AuthoredEventDelivery{
        .Event = occurrence.At.Event,
        .Sequence = occurrence.Sequence,
        .Root = occurrence.Root,
        .Source = occurrence.At.Source,
        .Payload = &occurrence.Payload,
        .Cause = occurrence.Cause,
        .Tick = tick,
    };
}
}

AuthoredEventSubscriptionKey AuthoredEventSubscribers::Add(AuthoredEventId event, EntityId source,
                                                           Subscriber subscriber)
{
    const std::size_t index = AuthoredEventRegistry::IndexOf(event);
    if (index >= ByEvent.size())
        ByEvent.resize(index + 1);
    subscriber.Serial = ++NextSerial;
    SubscriberList& list = source.IsValid() ? ByEvent[index].BySource[source] : ByEvent[index].Anywhere;
    list.Entries.push_back(subscriber);
    return AuthoredEventSubscriptionKey{ .Event = event, .Source = source, .Serial = subscriber.Serial };
}

void AuthoredEventSubscribers::Remove(const AuthoredEventSubscriptionKey& key,
                                      AuthoredEventSubscriptionGeneration generation)
{
    const std::size_t index = AuthoredEventRegistry::IndexOf(key.Event);
    if (!key.Event.IsValid() || index >= ByEvent.size())
        return;
    EventSubscribers& subscribers = ByEvent[index];
    SubscriberList* list = &subscribers.Anywhere;
    if (key.Source.IsValid())
    {
        const auto heard = subscribers.BySource.find(key.Source);
        if (heard == subscribers.BySource.end())
            return;
        list = &heard->second;
    }

    const auto found = std::ranges::lower_bound(list->Entries, key.Serial, {}, &Subscriber::Serial);
    if (found == list->Entries.end() || found->Serial != key.Serial || found->Generation != generation || !found->Live)
        return;
    found->Live = false;
    ++list->Removed;
    if (Delivering)
    {
        RemovedMeanwhile = true;
        return;
    }
    Compact(*list);
    if (key.Source.IsValid() && list->Entries.empty())
        subscribers.BySource.erase(key.Source);
}

void AuthoredEventSubscribers::Compact(SubscriberList& list)
{
    if (list.Removed * 2 <= list.Entries.size())
        return;
    std::erase_if(list.Entries, [](const Subscriber& subscriber) { return !subscriber.Live; });
    list.Removed = 0;
}

void AuthoredEventSubscribers::EndDelivering()
{
    Delivering = false;
    if (!RemovedMeanwhile)
        return;
    for (EventSubscribers& subscribers : ByEvent)
    {
        Compact(subscribers.Anywhere);
        std::erase_if(subscribers.BySource, [](auto& entry) {
            Compact(entry.second);
            return entry.second.Entries.empty();
        });
    }
    RemovedMeanwhile = false;
}

AuthoredEventSubscribers::Hearing AuthoredEventSubscribers::ListsFor(const AuthoredEventAddress& at) const
{
    Hearing hearing;
    const std::size_t index = AuthoredEventRegistry::IndexOf(at.Event);
    if (index >= ByEvent.size())
        return hearing;
    const EventSubscribers& subscribers = ByEvent[index];
    if (at.HeardAnywhere)
        hearing.Anywhere = &subscribers.Anywhere;
    if (const auto found = subscribers.BySource.find(at.Source);
        at.Source.IsValid() && found != subscribers.BySource.end())
        hearing.AtSource = &found->second;
    return hearing;
}

std::size_t AuthoredEventSubscribers::CountHearing(const AuthoredEventAddress& at, std::uint64_t lastSerial) const
{
    std::size_t count = 0;
    const Hearing hearing = ListsFor(at);
    for (const SubscriberList* list : { hearing.Anywhere, hearing.AtSource })
        if (list != nullptr)
            count += static_cast<std::size_t>(std::ranges::count_if(list->Entries, [&](const Subscriber& subscriber) {
                return Hears(subscriber, at, lastSerial);
            }));
    return count;
}

void AuthoredEventSubscribers::Deliver(const AuthoredOccurrence& occurrence, std::uint64_t lastSerial,
                                       std::uint64_t tick)
{
    const AuthoredEventDelivery delivery = DeliveryOf(occurrence, tick);
    std::size_t anywhere = 0;
    std::size_t atSource = 0;
    const auto next = [](const SubscriberList* list, std::size_t position) {
        return list != nullptr && position < list->Entries.size() ? &list->Entries[position] : nullptr;
    };
    while (true)
    {
        // Looked up each time: a subscriber may subscribe, which moves the lists.
        const Hearing hearing = ListsFor(occurrence.At);
        const Subscriber* everywhere = next(hearing.Anywhere, anywhere);
        const Subscriber* here = next(hearing.AtSource, atSource);
        if (everywhere == nullptr && here == nullptr)
            return;
        const bool takeHere = everywhere == nullptr || (here != nullptr && here->Serial < everywhere->Serial);
        const Subscriber subscriber = takeHere ? *here : *everywhere;
        ++(takeHere ? atSource : anywhere);
        if (Hears(subscriber, occurrence.At, lastSerial))
            subscriber.Deliver(subscriber.Target, delivery);
    }
}

std::size_t AuthoredEventSubscribers::LiveCount() const
{
    std::size_t live = 0;
    for (const EventSubscribers& subscribers : ByEvent)
    {
        live += subscribers.Anywhere.Entries.size() - subscribers.Anywhere.Removed;
        for (const auto& [source, list] : subscribers.BySource)
            live += list.Entries.size() - list.Removed;
    }
    return live;
}
