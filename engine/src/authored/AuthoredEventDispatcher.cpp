#include <authored/AuthoredEventDispatcher.h>

#include <core/logging/Logger.h>
#include <ecs/ComponentTypeId.h>
#include <ecs/World.h>

#include <algorithm>
#include <cassert>
#include <string_view>
#include <utility>

namespace
{
    // One whose subscribers all left still costs one, so no chain is free.
    [[nodiscard]] std::size_t CostOf(std::size_t subscribers)
    {
        return subscribers == 0 ? 1 : subscribers;
    }
}

AuthoredEventDispatcher::AuthoredEventDispatcher(const AuthoredEventRegistry& registry, Logger& log)
    : Events(registry)
    , Log(log)
    , Link(std::make_shared<AuthoredEventSubscription::Link>())
    , ReceiverLink(std::make_shared<AuthoredEventReceiverToken::Link>())
{
    Link->Target = this;
    ReceiverLink->Target = this;
    Ring.resize(kDefaultCapacity + 1);
}

AuthoredEventDispatcher::~AuthoredEventDispatcher()
{
    Link->Target = nullptr;
    ReceiverLink->Target = nullptr;
}

void AuthoredEventDispatcher::SetCapacity(std::size_t capacity)
{
    if (capacity == 0)
        capacity = 1;
    if (Count != 0 || Draining)
    {
        PendingCapacity = capacity;
        return;
    }
    Ring.clear();
    Ring.resize(capacity + 1);
    Head = 0;
    PendingCapacity = 0;
}

void AuthoredEventDispatcher::ApplyPendingCapacity()
{
    if (PendingCapacity != 0 && Count == 0)
        SetCapacity(PendingCapacity);
}

bool AuthoredEventDispatcher::ReportOnce(std::vector<bool>& reported, AuthoredEventId event)
{
    const std::size_t index = AuthoredEventRegistry::IndexOf(event);
    if (reported.size() <= index)
        reported.resize(index + 1, false);
    if (reported[index])
        return false;
    reported[index] = true;
    return true;
}

HeldOccurrence AuthoredAnnouncement::Hold()
{
    if (State == Encoding::NotAsked)
    {
        Kept = Events.EncodeOccurrence(*this);
        State = Kept ? Encoding::Kept : Encoding::Refused;
    }
    return Kept;
}

HeldOccurrence AuthoredEventDispatcher::EncodeOccurrence(const AuthoredAnnouncement& announcement)
{
    const AuthoredEventId event = announcement.Address.Event;
    const AuthoredEventDefinition* definition = Events.Get(event);
    if (definition == nullptr)
        return {};
    HeldOccurrence held = Occurrences.Claim();
    AuthoredOccurrence& occurrence = Occurrences.Writable(held);
    announcement.Encode(announcement.Published, occurrence.Payload);
    ++Encoded;
    if (!AuthoredValuesSatisfyFields(occurrence.Payload.Values(), definition->Payload.Children))
    {
        if (ReportOnce(InvalidPayloadReported, event))
        {
            Log.Error("authored events: '{}' was announced with a payload its declaration does "
                      "not allow, and was refused (wrong kind, unlisted enum choice, or a "
                      "non-finite number).",
                      definition->Name);
        }
        return {};
    }

    const AuthoredEventSequence sequence{ ++NextSequence };
    occurrence.At = announcement.Address;
    occurrence.Sequence = sequence;
    occurrence.Root = Delivering ? Delivering->Root : sequence;
    occurrence.Cause = AuthoredEventCause{ announcement.Options.Cause,
                                           Delivering ? Delivering->Sequence : AuthoredEventSequence{} };
    occurrence.HappenedAt = announcement.Options.HappenedAt;
    CheckSource(event, announcement.Address.Source);
    return held;
}

AuthoredAnnouncement AuthoredEventDispatcher::ComposeErased(EntityId source, AuthoredEventId event,
                                                            const void* published, EncodeFn encode,
                                                            const AuthoredAnnounceOptions& options)
{
    return AuthoredAnnouncement(
        *this, AuthoredEventAddress{ .Event = event, .Contract = Events.Revision(event), .Source = source },
        published, encode, options);
}

AuthoredEventReceipt AuthoredEventDispatcher::AnnounceErased(std::span<const EntityId> places, AuthoredEventId event,
                                                             const void* published, EncodeFn encode,
                                                             const AuthoredAnnounceOptions& options)
{
    assert(!Offering && "a receiver announces after it returns, not while it is offered something");
    AuthoredEventReceipt receipt;
    if (!Admitting || Events.Get(event) == nullptr)
    {
        ++Refused;
        receipt.Outcome = AuthoredAnnounceOutcome::Refused;
        return receipt;
    }
    bool first = true;
    for (const EntityId place : places)
    {
        if (places.size() > 1 && !place.IsValid())
            continue;
        AuthoredAnnouncement announcement = ComposeErased(place, event, published, encode, options);
        announcement.Address.HeardAnywhere = std::exchange(first, false);
        Offer(announcement, receipt);
    }
    return receipt;
}

AuthoredEventReceipt AuthoredEventDispatcher::AnnounceAuthored(EntityId source, const AuthoredEventHandle& event,
                                                               const AuthoredArguments& payload,
                                                               const AuthoredAnnounceOptions& options)
{
    const AuthoredEventId declared = Events.IsCurrent(event) ? event.Slot : AuthoredEventId{};
    return AnnounceErased(
        { &source, 1 }, declared, &payload,
        [](const void* published, AuthoredArguments& out) { out = *static_cast<const AuthoredArguments*>(published); },
        options);
}

// Subscribers first: one the queue has no room for is refused before anyone
// answers it, so its producer can announce it again.
void AuthoredEventDispatcher::Offer(AuthoredAnnouncement& announcement, AuthoredEventReceipt& receipt)
{
    const bool offered = QueueFor(announcement);
    if (offered)
    {
        Offering = true;
        for (const Receiver& receiver : Receivers)
            receiver.Take(receiver.Target, announcement, receipt);
        Offering = false;
    }

    if (!offered || announcement.State == AuthoredAnnouncement::Encoding::Refused)
    {
        ++Refused;
        // At a second place, whoever heard the first still did.
        if (receipt.Outcome == AuthoredAnnounceOutcome::Unheard)
            receipt.Outcome = AuthoredAnnounceOutcome::Refused;
    }
    else if (announcement.State == AuthoredAnnouncement::Encoding::Kept)
    {
        receipt.Outcome = AuthoredAnnounceOutcome::Heard;
    }
}

// False when a subscriber hears it here and it could not be queued.
bool AuthoredEventDispatcher::QueueFor(AuthoredAnnouncement& announcement)
{
    const std::uint64_t subscriptions = Subscribers.LastSerial();
    if (Subscribers.CountHearing(announcement.At(), subscriptions) == 0)
        return true;
    if (!HasRoom(announcement.At().Event))
        return false;
    HeldOccurrence held = announcement.Hold();
    if (!held)
        return false;
    Ring[(Head + Count) % Ring.size()] =
        Waiting{ .Occurrence = std::move(held), .LastSubscription = subscriptions };
    ++Count;
    return true;
}

bool AuthoredEventDispatcher::HasRoom(AuthoredEventId event)
{
    const std::size_t waiting = Delivering ? Count - 1 : Count;
    if (waiting < Capacity())
        return true;
    if (!QueueFullReported)
    {
        QueueFullReported = true;
        Log.Warn("authored events: the queue is full ({} waiting); '{}' was refused", waiting,
                 Events.Get(event)->Name);
    }
    return false;
}

void AuthoredEventDispatcher::CheckSource(AuthoredEventId event, EntityId source)
{
#ifndef NDEBUG
    if (SourceWorld == nullptr || !source.IsValid())
        return;
    const AuthoredEventDefinition* definition = Events.Get(event);
    if (definition == nullptr || definition->SourceComponent.empty())
        return;

    const ComponentId component =
        SourceWorld->GetComponentIdByType(MakeComponentTypeId(definition->SourceComponent));
    const bool carries = component != InvalidComponentId && SourceWorld->IsAlive(source)
                      && SourceWorld->HasComponent(source, component);
    if (carries || !ReportOnce(MissingSourceReported, event))
        return;
    Log.Warn("authored events: '{}' was announced by entity {}:{}, which does not carry its "
             "declared source component '{}'. It was still heard; the source is authoring "
             "metadata.",
             definition->Name, source.Index, source.Generation, definition->SourceComponent);
#else
    (void)event;
    (void)source;
#endif
}

AuthoredEventSubscription AuthoredEventDispatcher::SubscribeErased(const AuthoredEventHandle& event,
                                                                   EntityId source,
                                                                   void* target,
                                                                   DeliverFn deliver)
{
    if (!Events.IsCurrent(event) || target == nullptr || deliver == nullptr)
        return {};

    const AuthoredEventSubscriptionGeneration generation{ ++NextGeneration };
    const AuthoredEventSubscriptionKey key =
        Subscribers.Add(event.Slot, source,
                        AuthoredEventSubscribers::Subscriber{ .Generation = generation,
                                                              .Contract = event.Contract,
                                                              .Target = target,
                                                              .Deliver = deliver });
    return AuthoredEventSubscription(Link, key, generation);
}

void AuthoredEventDispatcher::Release(AuthoredEventSubscriptionKey key,
                                      AuthoredEventSubscriptionGeneration generation)
{
    Subscribers.Remove(key, generation);
}

AuthoredEventReceiverToken AuthoredEventDispatcher::ReceiveErased(void* target, TakeFn take)
{
    assert(!Offering && "receivers do not change while they are offered something");
    const Receiver receiver{ .Key = AuthoredEventReceiverKey{ ++NextReceiver },
                             .Generation = AuthoredEventSubscriptionGeneration{ ++NextGeneration },
                             .Target = target,
                             .Take = take };
    Receivers.push_back(receiver);
    return AuthoredEventReceiverToken(ReceiverLink, receiver.Key, receiver.Generation);
}

void AuthoredEventDispatcher::Release(AuthoredEventReceiverKey key, AuthoredEventSubscriptionGeneration generation)
{
    assert(!Offering && "receivers do not change while they are offered something");
    std::erase_if(Receivers, [&](const Receiver& receiver) {
        return receiver.Key == key && receiver.Generation == generation;
    });
}

void AuthoredEventDispatcher::Deliver(const Waiting& waiting, std::uint64_t tick)
{
    const AuthoredOccurrence& occurrence = *waiting.Occurrence;
    Delivering = InFlight{ .Root = occurrence.Root, .Sequence = occurrence.Sequence };

    TraceRing[TraceNext] = AuthoredEventTraceRecord{
        .Event = occurrence.At.Event,
        .Sequence = occurrence.Sequence,
        .Root = occurrence.Root,
        .Source = occurrence.At.Source,
        .Cause = occurrence.Cause,
    };
    TraceNext = (TraceNext + 1) % kTraceDepth;
    TraceSize = std::min(TraceSize + 1, kTraceDepth);

    Subscribers.Deliver(occurrence, waiting.LastSubscription, tick);
}

namespace
{
    // A subscriber that throws leaves its occurrence at the head for the next
    // drain and the dispatcher neither draining nor delivering.
    template<typename InFlightState>
    class DrainScope
    {
    public:
        DrainScope(bool& draining, InFlightState& delivering, AuthoredEventSubscribers& subscribers)
            : Draining(draining)
            , Delivering(delivering)
            , Subscribers(subscribers)
        {
            Draining = true;
            Subscribers.BeginDelivering();
        }
        ~DrainScope()
        {
            Subscribers.EndDelivering();
            Delivering.reset();
            Draining = false;
        }
        DrainScope(const DrainScope&) = delete;
        DrainScope& operator=(const DrainScope&) = delete;

    private:
        bool& Draining;
        InFlightState& Delivering;
        AuthoredEventSubscribers& Subscribers;
    };
}

AuthoredEventDrainResult AuthoredEventDispatcher::Drain(std::uint64_t tick)
{
    AuthoredEventDrainResult result;
    if (Draining)
    {
        Log.Error("authored events: a drain was requested from inside a delivery and refused");
        return result;
    }

    std::size_t spent = 0;
    bool exhausted = false;
    {
        const DrainScope scope(Draining, Delivering, Subscribers);
        while (Count != 0)
        {
            Waiting& waiting = Ring[Head];
            const std::size_t cost =
                CostOf(Subscribers.CountHearing(waiting.Occurrence->At, waiting.LastSubscription));
            if (spent != 0 && spent + cost > Budget)
            {
                exhausted = true;
                break;
            }
            // Popped only after delivery, so one whose subscriber throws is delivered again.
            Deliver(waiting, tick);
            spent += cost;
            waiting.Occurrence.Reset();
            Head = (Head + 1) % Ring.size();
            --Count;
            ++result.Delivered;
        }
    }

    if (exhausted)
        HandleExhaustion(tick, result);
    else
        Suspects.clear();

    result.Remaining = Count;
    QueueFullReported = false;
    ApplyPendingCapacity();
    return result;
}

void AuthoredEventDispatcher::HandleExhaustion(std::uint64_t tick, AuthoredEventDrainResult& result)
{
    result.BudgetExceeded = true;

    std::vector<AuthoredEventSequence> waitingRoots;
    for (std::size_t offset = 0; offset < Count; ++offset)
    {
        const AuthoredEventSequence root = Ring[(Head + offset) % Ring.size()].Occurrence->Root;
        if (std::ranges::find(waitingRoots, root) == waitingRoots.end())
            waitingRoots.push_back(root);
    }

    Log.Error("authored events: the drain at tick {} spent its budget of {} subscriber calls "
              "with {} occurrences still queued for the next drain",
              tick, Budget, Count);
    ReportTrace("most recent deliveries");

    std::vector<Suspect> suspects;
    for (const AuthoredEventSequence root : waitingRoots)
    {
        const auto previous = std::ranges::find(Suspects, root, &Suspect::Root);
        const std::size_t exhaustions = previous != Suspects.end() ? previous->Exhaustions + 1 : 1;
        if (exhaustions < QuarantineAfter)
        {
            suspects.push_back(Suspect{ .Root = root, .Exhaustions = exhaustions });
            continue;
        }

        std::size_t discarded = 0;
        Discard(root, discarded);
        Quarantine = AuthoredEventQuarantine{
            .Root = root,
            .Tick = tick,
            .Discarded = discarded,
            .Trace = TraceSnapshot(),
        };
        HasQuarantine = true;
        ++result.QuarantinedRoots;
        Log.Error("authored events: the chain started by occurrence #{} was still running after "
                  "{} exhausted drains and is quarantined; {} queued occurrences were discarded",
                  root.Value, exhaustions, discarded);
        assert(!TrapOnQuarantine && "authored event chain quarantined; see the log for its trace");
    }
    Suspects = std::move(suspects);
}

void AuthoredEventDispatcher::Discard(AuthoredEventSequence root, std::size_t& discarded)
{
    std::size_t kept = 0;
    for (std::size_t offset = 0; offset < Count; ++offset)
    {
        Waiting& read = Ring[(Head + offset) % Ring.size()];
        if (read.Occurrence->Root == root)
        {
            read.Occurrence.Reset();
            ++discarded;
            continue;
        }
        if (kept != offset)
            std::swap(Ring[(Head + kept) % Ring.size()], read);
        ++kept;
    }
    Count = kept;
}

std::vector<AuthoredEventTraceRecord> AuthoredEventDispatcher::TraceSnapshot() const
{
    std::vector<AuthoredEventTraceRecord> snapshot;
    snapshot.reserve(TraceSize);
    const std::size_t first = (TraceNext + kTraceDepth - TraceSize) % kTraceDepth;
    for (std::size_t offset = 0; offset < TraceSize; ++offset)
        snapshot.push_back(TraceRing[(first + offset) % kTraceDepth]);
    return snapshot;
}

void AuthoredEventDispatcher::ReportTrace(const char* heading) const
{
    Log.Error("authored events: {}, oldest first:", heading);
    for (const AuthoredEventTraceRecord& record : TraceSnapshot())
    {
        const AuthoredEventDefinition* definition = Events.Get(record.Event);
        const std::string_view name = definition != nullptr ? std::string_view(definition->Name)
                                                            : std::string_view("<retired>");
        Log.Error("  #{} {} from {}:{} (chain #{}, caused by occurrence #{}, request #{})",
                  record.Sequence.Value, name, record.Source.Index, record.Source.Generation,
                  record.Root.Value, record.Cause.Event.Value, record.Cause.Invocation.Value);
    }
}
