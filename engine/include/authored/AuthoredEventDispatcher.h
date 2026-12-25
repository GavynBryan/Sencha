#pragma once

#include <authored/AuthoredApiDefinition.h>
#include <authored/AuthoredBindingToken.h>
#include <authored/AuthoredEventRegistry.h>
#include <authored/AuthoredEventSubscribers.h>
#include <authored/AuthoredOccurrence.h>
#include <authored/AuthoredValue.h>
#include <authored/VerbId.h>
#include <core/containers/BoundedRing.h>
#include <ecs/EntityId.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <type_traits>
#include <vector>

class Logger;
class World;

struct AuthoredEventTraceRecord
{
    AuthoredEventId Event;
    AuthoredEventSequence Sequence;
    AuthoredEventSequence Root;
    EntityId Source;
    AuthoredEventCause Cause;
};

struct AuthoredEventQuarantine
{
    AuthoredEventSequence Root;
    std::uint64_t Tick = 0;
    std::size_t Discarded = 0;
    // Oldest first.
    std::vector<AuthoredEventTraceRecord> Trace;
};

struct AuthoredEventDrainResult
{
    std::size_t Delivered = 0;
    std::size_t Remaining = 0;
    bool BudgetExceeded = false;
    std::size_t QuarantinedRoots = 0;
};

enum class AuthoredAnnounceOutcome : std::uint8_t
{
    // Nobody listens for it here: nothing was encoded or queued.
    Unheard,
    // Someone listens for it here. Whether an authored answer will run is the receipt's Admitted.
    Heard,
    // Undeclared, a payload the declaration does not allow, a full queue, or closed admission. Nobody heard it.
    Refused,
};

struct AuthoredEventReceipt
{
    AuthoredAnnounceOutcome Outcome = AuthoredAnnounceOutcome::Unheard;
    // Authored answers that will run for it, and those turned away for want of room.
    std::uint32_t Admitted = 0;
    std::uint32_t NoRoom = 0;
};

enum class AuthoredEventReadiness : std::uint8_t
{
    Unanswered,
    // Something here listens for it, and would not act on it now.
    Blocked,
    Available,
};

// What an event would bring about if it were announced now.
struct AuthoredEventAvailability
{
    AuthoredEventReadiness Readiness = AuthoredEventReadiness::Unanswered;
    // False on a machine that is not told everything the answer rests on.
    bool RuntimeStateKnown = true;
};

struct AuthoredAnnounceOptions
{
    InvocationId Cause{};
    std::optional<std::uint64_t> HappenedAt{};
};

class AuthoredEventDispatcher;

using AuthoredEventSubscription =
    AuthoredBindingToken<AuthoredEventDispatcher, AuthoredEventSubscriptionKey,
                         AuthoredEventSubscriptionGeneration>;

using AuthoredEventReceiverToken =
    AuthoredBindingToken<AuthoredEventDispatcher, AuthoredEventReceiverKey, AuthoredEventSubscriptionGeneration>;

// An event as its producer states it, not yet encoded. Reads the producer's
// struct, so it is gone before that is.
class AuthoredAnnouncement
{
public:
    [[nodiscard]] const AuthoredEventAddress& At() const { return Address; }
    [[nodiscard]] std::optional<std::uint64_t> HappenedAt() const { return Options.HappenedAt; }

    // Encodes on the first call; empty when the declaration does not allow the payload.
    [[nodiscard]] HeldOccurrence Hold();

private:
    friend AuthoredEventDispatcher;
    using EncodeFn = void (*)(const void*, AuthoredArguments&);

    enum class Encoding : std::uint8_t
    {
        NotAsked,
        Kept,
        Refused,
    };

    AuthoredAnnouncement(AuthoredEventDispatcher& events, AuthoredEventAddress address, const void* published,
                         EncodeFn encode, const AuthoredAnnounceOptions& options)
        : Events(events)
        , Address(address)
        , Published(published)
        , Encode(encode)
        , Options(options)
    {
    }

    AuthoredEventDispatcher& Events;
    AuthoredEventAddress Address;
    const void* Published;
    EncodeFn Encode;
    AuthoredAnnounceOptions Options;
    Encoding State = Encoding::NotAsked;
    HeldOccurrence Kept;
};

template<typename E>
concept HasAuthoredEvent = requires(const E& event, AuthoredArguments& payload) {
    AuthoredApiDefinition<E>::EventName;
    AuthoredApiDefinition<E>::Encode(event, payload);
};

// Tells whoever listens that something happened: receivers at once, native
// subscribers at the next Drain, first in first out. Owner-thread only.
// docs/gameplay/authored-api.md, "Events".
class AuthoredEventDispatcher
{
public:
    static constexpr std::size_t kDefaultBudget = 4096;
    static constexpr std::size_t kDefaultCapacity = 4096;
    static constexpr std::size_t kTraceDepth = 32;

    AuthoredEventDispatcher(const AuthoredEventRegistry& registry, Logger& log);
    ~AuthoredEventDispatcher();

    AuthoredEventDispatcher(const AuthoredEventDispatcher&) = delete;
    AuthoredEventDispatcher& operator=(const AuthoredEventDispatcher&) = delete;
    AuthoredEventDispatcher(AuthoredEventDispatcher&&) = delete;
    AuthoredEventDispatcher& operator=(AuthoredEventDispatcher&&) = delete;

    [[nodiscard]] const AuthoredEventRegistry& Registry() const { return Events; }

    // `source` is the entity it happened at, or invalid for none.
    template<HasAuthoredEvent E>
    AuthoredEventReceipt Announce(EntityId source, const E& event, const AuthoredAnnounceOptions& options = {})
    {
        return AnnounceErased({ &source, 1 }, IdOf<E>(), &event, &EncodeAs<E>, options);
    }

    // An event content put together itself: one value for each field its declaration has, in order.
    // Refused when the handle is stale.
    AuthoredEventReceipt AnnounceAuthored(EntityId source, const AuthoredEventHandle& event,
                                          const AuthoredArguments& payload,
                                          const AuthoredAnnounceOptions& options = {});

    // One happening with an end at each valid entity: each hears it at itself,
    // and whoever listens anywhere hears it once, at the first.
    template<HasAuthoredEvent E>
    AuthoredEventReceipt AnnounceAtEach(std::span<const EntityId> places, const E& event,
                                        const AuthoredAnnounceOptions& options = {})
    {
        return AnnounceErased(places, IdOf<E>(), &event, &EncodeAs<E>, options);
    }

    // Asks the receivers who would answer it at `source`. Nobody hears it, and whoever
    // listens anywhere does not count. docs/gameplay/responses.md, "Availability".
    template<HasAuthoredEvent E>
    [[nodiscard]] AuthoredEventAvailability Availability(EntityId source, const E& event)
    {
        return JudgeErased(source, IdOf<E>(), &event, &EncodeAs<E>);
    }

    // Offers every announcement to `target` as it is made, in the order received.
    // It adds what it admitted to the receipt, and announces and receives nothing
    // until it returns. `Judge` raises the readiness of one that is only asked
    // about, and never lowers it.
    template<auto Take, auto Judge = nullptr, typename T>
        requires std::is_invocable_v<decltype(Take), T&, AuthoredAnnouncement&, AuthoredEventReceipt&>
    [[nodiscard]] AuthoredEventReceiverToken Receive(T& target)
    {
        JudgeFn judge = nullptr;
        if constexpr (std::is_invocable_v<decltype(Judge), T&, AuthoredAnnouncement&, AuthoredEventAvailability&>)
            judge = [](void* self, AuthoredAnnouncement& announcement, AuthoredEventAvailability& answer) {
                std::invoke(Judge, *static_cast<T*>(self), announcement, answer);
            };
        return ReceiveErased(
            &target,
            [](void* self, AuthoredAnnouncement& announcement, AuthoredEventReceipt& receipt) {
                std::invoke(Take, *static_cast<T*>(self), announcement, receipt);
            },
            judge);
    }

    // An invalid source hears every entity. A stale handle subscribes nothing,
    // and a subscription stops hearing the event once its contract moves. It
    // hears what is announced after it is made.
    template<auto Deliver, typename T>
        requires std::is_invocable_v<decltype(Deliver), T&, const AuthoredEventDelivery&>
    [[nodiscard]] AuthoredEventSubscription Subscribe(const AuthoredEventHandle& event,
                                                      EntityId source,
                                                      T& target)
    {
        return SubscribeErased(event, source, &target,
                               [](void* self, const AuthoredEventDelivery& delivery) {
                                   Deliver(*static_cast<T*>(self), delivery);
                               });
    }

    // Refused from inside a delivery.
    AuthoredEventDrainResult Drain(std::uint64_t tick);

    // Subscriber calls per drain. An occurrence is never split across drains.
    void SetBudget(std::size_t budget) { Budget = budget == 0 ? 1 : budget; }
    [[nodiscard]] std::size_t BudgetPerDrain() const { return Budget; }

    // Waiting occurrences, not counting the one being delivered. Applied once
    // the queue is empty.
    void SetCapacity(std::size_t capacity);
    [[nodiscard]] std::size_t Capacity() const { return Queue.Capacity() - 1; }

    // Consecutive exhausted drains before a chain is quarantined.
    void SetQuarantineAfter(std::size_t drains) { QuarantineAfter = drains == 0 ? 1 : drains; }
    [[nodiscard]] std::size_t QuarantineAfterDrains() const { return QuarantineAfter; }

    void SetTrapOnQuarantine(bool trap) { TrapOnQuarantine = trap; }

    // For the development-build source-component check; null disables it.
    void SetWorld(const World* world) { SourceWorld = world; }

    void CloseAdmission() { Admitting = false; }
    [[nodiscard]] bool IsAdmitting() const { return Admitting; }

    [[nodiscard]] bool IsDraining() const { return Draining; }
    [[nodiscard]] std::size_t Queued() const { return Queue.Size(); }
    [[nodiscard]] std::size_t SubscriptionCount() const { return Subscribers.LiveCount(); }
    [[nodiscard]] std::uint64_t RefusedCount() const { return Refused; }
    // Payloads encoded: at most one for each place an event is announced at, and for each question about who would
    // answer one.
    [[nodiscard]] std::uint64_t EncodedCount() const { return Encoded; }
    // Occurrences someone still keeps.
    [[nodiscard]] std::size_t OccurrencesHeld() const { return Occurrences.InUse(); }

    [[nodiscard]] const AuthoredEventQuarantine* LastQuarantine() const
    {
        return HasQuarantine ? &Quarantine : nullptr;
    }

private:
    friend AuthoredEventSubscription;
    friend AuthoredEventReceiverToken;
    friend AuthoredAnnouncement;

    using EncodeFn = AuthoredAnnouncement::EncodeFn;
    using DeliverFn = AuthoredEventSubscribers::DeliverFn;
    using TakeFn = void (*)(void*, AuthoredAnnouncement&, AuthoredEventReceipt&);
    using JudgeFn = void (*)(void*, AuthoredAnnouncement&, AuthoredEventAvailability&);

    struct Waiting
    {
        HeldOccurrence Occurrence;
        // The subscriptions made before it was announced.
        std::uint64_t LastSubscription = 0;
    };

    struct Receiver
    {
        AuthoredEventReceiverKey Key;
        AuthoredEventSubscriptionGeneration Generation;
        void* Target = nullptr;
        TakeFn Take = nullptr;
        // Null for one that never answers.
        JudgeFn Judge = nullptr;
    };

    struct InFlight
    {
        AuthoredEventSequence Root;
        AuthoredEventSequence Sequence;
    };

    struct Suspect
    {
        AuthoredEventSequence Root;
        std::size_t Exhaustions = 0;
    };

    template<typename E>
    static void EncodeAs(const void* published, AuthoredArguments& payload)
    {
        AuthoredApiDefinition<E>::Encode(*static_cast<const E*>(published), payload);
    }

    template<typename E>
    AuthoredEventId IdOf() const
    {
        struct Cache
        {
            AuthoredEventCatalogId Catalog;
            AuthoredEventId Id;
        };
        static Cache cache;
        if (cache.Catalog != Events.Catalog() || !cache.Id.IsValid())
        {
            cache.Catalog = Events.Catalog();
            cache.Id = Events.Find(kAuthoredEventName<E>);
        }
        return cache.Id;
    }

    AuthoredEventReceipt AnnounceErased(std::span<const EntityId> places, AuthoredEventId event,
                                        const void* published, EncodeFn encode,
                                        const AuthoredAnnounceOptions& options);
    [[nodiscard]] AuthoredAnnouncement ComposeErased(EntityId source, AuthoredEventId event, const void* published,
                                                     EncodeFn encode, const AuthoredAnnounceOptions& options);
    [[nodiscard]] AuthoredEventAvailability JudgeErased(EntityId source, AuthoredEventId event, const void* published,
                                                        EncodeFn encode);
    void Offer(AuthoredAnnouncement& announcement, AuthoredEventReceipt& receipt);
    [[nodiscard]] bool QueueFor(AuthoredAnnouncement& announcement);
    [[nodiscard]] HeldOccurrence EncodeOccurrence(const AuthoredAnnouncement& announcement);
    [[nodiscard]] bool HasRoom(AuthoredEventId event);

    [[nodiscard]] AuthoredEventSubscription SubscribeErased(const AuthoredEventHandle& event,
                                                            EntityId source, void* target,
                                                            DeliverFn deliver);
    void Release(AuthoredEventSubscriptionKey key, AuthoredEventSubscriptionGeneration generation);
    [[nodiscard]] AuthoredEventReceiverToken ReceiveErased(void* target, TakeFn take, JudgeFn judge);
    void Release(AuthoredEventReceiverKey key, AuthoredEventSubscriptionGeneration generation);

    void Deliver(const Waiting& waiting, std::uint64_t tick);
    void ApplyPendingCapacity();
    void HandleExhaustion(std::uint64_t tick, AuthoredEventDrainResult& result);
    void ReportTrace(const char* heading) const;
    void CheckSource(AuthoredEventId event, EntityId source);
    [[nodiscard]] static bool ReportOnce(std::vector<bool>& reported, AuthoredEventId event);

    const AuthoredEventRegistry& Events;
    Logger& Log;
    std::shared_ptr<AuthoredEventSubscription::Link> Link;
    std::shared_ptr<AuthoredEventReceiverToken::Link> ReceiverLink;

    // Before everything that holds an occurrence, so it ends after them.
    AuthoredOccurrencePool Occurrences;

    // One slot more than Capacity(), which the occurrence being delivered
    // occupies. Never resized while anything is queued.
    BoundedRing<Waiting> Queue{ kDefaultCapacity + 1 };
    std::size_t PendingCapacity = 0;

    AuthoredEventSubscribers Subscribers;
    std::vector<Receiver> Receivers;
    std::uint32_t NextReceiver = 0;
    std::uint32_t NextGeneration = 0;

    std::uint64_t NextSequence = 0;
    std::size_t Budget = kDefaultBudget;
    std::size_t QuarantineAfter = 2;
    bool Admitting = true;
    bool Draining = false;
    bool Offering = false;
    bool TrapOnQuarantine = false;
    std::uint64_t Refused = 0;
    std::uint64_t Encoded = 0;
    bool QueueFullReported = false;

    std::optional<InFlight> Delivering;
    std::vector<Suspect> Suspects;

    BoundedRing<AuthoredEventTraceRecord> Recent{ kTraceDepth };

    AuthoredEventQuarantine Quarantine;
    bool HasQuarantine = false;

    const World* SourceWorld = nullptr;
    std::vector<bool> MissingSourceReported;
    std::vector<bool> InvalidPayloadReported;
};
