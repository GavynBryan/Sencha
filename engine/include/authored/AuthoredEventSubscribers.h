#pragma once

#include <authored/AuthoredEventId.h>
#include <authored/AuthoredOccurrence.h>
#include <ecs/EntityId.h>

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

// Payload is valid only for the duration of the call.
struct AuthoredEventDelivery
{
    AuthoredEventId Event;
    AuthoredEventSequence Sequence;
    // The first occurrence of the chain this one belongs to.
    AuthoredEventSequence Root;
    EntityId Source;
    const AuthoredArguments* Payload = nullptr;
    AuthoredEventCause Cause;
    std::uint64_t Tick = 0;
};

// Native subscriptions, found by their event and the entity they hear, never by
// looking through the others.
class AuthoredEventSubscribers
{
public:
    using DeliverFn = void (*)(void* target, const AuthoredEventDelivery& delivery);

    struct Subscriber
    {
        std::uint64_t Serial = 0;
        AuthoredEventSubscriptionGeneration Generation;
        AuthoredEventRevision Contract;
        void* Target = nullptr;
        DeliverFn Deliver = nullptr;
        bool Live = true;
    };

    // An invalid source hears every entity.
    AuthoredEventSubscriptionKey Add(AuthoredEventId event, EntityId source, Subscriber subscriber);
    void Remove(const AuthoredEventSubscriptionKey& key, AuthoredEventSubscriptionGeneration generation);

    // The subscriptions made so far. One hears only what is announced after it.
    [[nodiscard]] std::uint64_t LastSerial() const { return NextSerial; }

    [[nodiscard]] std::size_t CountHearing(const AuthoredEventAddress& at, std::uint64_t lastSerial) const;
    // In the order they subscribed. A subscriber may subscribe or unsubscribe meanwhile.
    void Deliver(const AuthoredOccurrence& occurrence, std::uint64_t lastSerial, std::uint64_t tick);

    // While one is in progress, a removed entry is only marked.
    void BeginDelivering() { Delivering = true; }
    void EndDelivering();

    [[nodiscard]] std::size_t LiveCount() const;

private:
    // Sorted by Serial.
    struct SubscriberList
    {
        std::vector<Subscriber> Entries;
        std::size_t Removed = 0;
    };

    struct EventSubscribers
    {
        SubscriberList Anywhere;
        std::unordered_map<EntityId, SubscriberList, EntityIdHash> BySource;
    };

    // Either may be null.
    struct Hearing
    {
        const SubscriberList* Anywhere = nullptr;
        const SubscriberList* AtSource = nullptr;
    };

    [[nodiscard]] Hearing ListsFor(const AuthoredEventAddress& at) const;
    static void Compact(SubscriberList& list);

    // Indexed by the event's slot.
    std::vector<EventSubscribers> ByEvent;
    std::uint64_t NextSerial = 0;
    bool Delivering = false;
    bool RemovedMeanwhile = false;
};
