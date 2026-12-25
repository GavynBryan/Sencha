#pragma once

#include <authored/AuthoredEventId.h>
#include <authored/AuthoredValue.h>
#include <authored/VerbId.h>
#include <ecs/EntityId.h>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <utility>
#include <vector>

// The verb request whose operation announced an occurrence, and the occurrence
// being delivered at the time. Either may be absent.
struct AuthoredEventCause
{
    InvocationId Invocation;
    AuthoredEventSequence Event;
};

// What a listener is found by: the event, and the entity it happened at, if any.
struct AuthoredEventAddress
{
    AuthoredEventId Event;
    AuthoredEventRevision Contract;
    EntityId Source;
    // False at the second place of one happening: whoever listens anywhere heard it at the first.
    bool HeardAnywhere = true;
};

// One announced event, encoded once and shared by everyone who heard it.
struct AuthoredOccurrence
{
    AuthoredEventAddress At;
    AuthoredEventSequence Sequence;
    // The first occurrence of the chain this one belongs to.
    AuthoredEventSequence Root;
    AuthoredEventCause Cause;
    // The tick it happened in, where that was before the one it was announced in.
    std::optional<std::uint64_t> HappenedAt;
    AuthoredArguments Payload;

    // Whoever its declaration says is responsible, at `member` of the payload, or no one.
    [[nodiscard]] EntityId Instigator(std::uint16_t member) const
    {
        EntityId instigator;
        if (member < Payload.Size())
            (void)Payload.TryGetEntity(member, instigator);
        return instigator;
    }
};

class AuthoredOccurrencePool;

// Keeps one occurrence readable. Owner-thread only, and gone before the
// dispatcher that announced it.
class HeldOccurrence
{
public:
    HeldOccurrence() = default;
    ~HeldOccurrence() { Reset(); }
    HeldOccurrence(const HeldOccurrence& other);
    HeldOccurrence(HeldOccurrence&& other) noexcept
        : Pool(std::exchange(other.Pool, nullptr))
        , Slot(other.Slot)
    {
    }
    HeldOccurrence& operator=(HeldOccurrence other) noexcept
    {
        std::swap(Pool, other.Pool);
        std::swap(Slot, other.Slot);
        return *this;
    }

    void Reset();

    [[nodiscard]] explicit operator bool() const { return Pool != nullptr; }
    [[nodiscard]] const AuthoredOccurrence& operator*() const;
    [[nodiscard]] const AuthoredOccurrence* operator->() const { return &**this; }

private:
    friend AuthoredOccurrencePool;
    HeldOccurrence(AuthoredOccurrencePool& pool, std::uint32_t slot)
        : Pool(&pool)
        , Slot(slot)
    {
    }

    AuthoredOccurrencePool* Pool = nullptr;
    std::uint32_t Slot = 0;
};

// Reuses each slot's payload storage, and never moves a slot. Holds as many as
// its holders keep, so their queues are what bound it.
class AuthoredOccurrencePool
{
public:
    AuthoredOccurrencePool() = default;
    ~AuthoredOccurrencePool();
    AuthoredOccurrencePool(const AuthoredOccurrencePool&) = delete;
    AuthoredOccurrencePool& operator=(const AuthoredOccurrencePool&) = delete;

    [[nodiscard]] HeldOccurrence Claim();
    // For the announcer, before anyone else holds it.
    [[nodiscard]] AuthoredOccurrence& Writable(const HeldOccurrence& held);

    [[nodiscard]] std::size_t InUse() const { return Slots.size() - Free.size(); }

private:
    friend HeldOccurrence;

    struct Entry
    {
        AuthoredOccurrence Occurrence;
        std::uint32_t Holders = 0;
    };

    std::deque<Entry> Slots;
    std::vector<std::uint32_t> Free;
};
