#pragma once

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

// The newest Capacity() values, oldest first. Storage is sized once, so recording
// allocates nothing; a wrap counts what it overwrote, because a history that
// quietly lost its beginning explains the wrong thing.
template<typename T>
class BoundedRing
{
public:
    // At least one: a ring with no room records nothing, which reads like nothing happened.
    explicit BoundedRing(std::size_t capacity)
        : Entries(std::max<std::size_t>(capacity, 1))
    {
    }

    void Push(T value)
    {
        if (IsFull())
            ++Dropped;
        else
            ++Live;
        ++Pushes;
        Entries[Next] = std::move(value);
        Next = (Next + 1) % Entries.size();
    }

    // Stays where it is while others are pushed, until the ring is full.
    [[nodiscard]] T& Oldest()
    {
        assert(Live != 0);
        return Entries[SlotOf(0)];
    }

    void PopOldest()
    {
        assert(Live != 0);
        Entries[SlotOf(0)] = T{};
        --Live;
    }

    // Takes out those `isGone` answers true for, keeps the others in order, and answers how many went.
    template<typename F>
    std::size_t EraseIf(F&& isGone)
    {
        std::size_t kept = 0;
        const std::size_t first = SlotOf(0);
        for (std::size_t offset = 0; offset < Live; ++offset)
        {
            T& entry = Entries[(first + offset) % Entries.size()];
            if (isGone(std::as_const(entry)))
                entry = T{};
            else if (kept++ != offset)
                std::swap(Entries[(first + kept - 1) % Entries.size()], entry);
        }
        const std::size_t erased = Live - kept;
        Live = kept;
        Next = (first + kept) % Entries.size();
        return erased;
    }

    template<typename F>
    void ForEach(F&& visit) const
    {
        for (std::size_t offset = 0; offset < Live; ++offset)
            visit(Entries[SlotOf(offset)]);
    }

    // Those pushed since `seen` was last moved on, which this does. Answers how many were overwritten unseen.
    template<typename F>
    std::uint64_t ForEachSince(std::uint64_t& seen, F&& visit) const
    {
        const std::uint64_t fresh = Pushes - std::exchange(seen, Pushes);
        const std::size_t kept = static_cast<std::size_t>(std::min<std::uint64_t>(fresh, Live));
        for (std::size_t offset = Live - kept; offset < Live; ++offset)
            visit(Entries[SlotOf(offset)]);
        return fresh - kept;
    }

    [[nodiscard]] std::vector<T> Snapshot() const
    {
        std::vector<T> ordered;
        ordered.reserve(Live);
        ForEach([&](const T& value) { ordered.push_back(value); });
        return ordered;
    }

    [[nodiscard]] std::size_t Size() const { return Live; }
    [[nodiscard]] bool IsEmpty() const { return Live == 0; }
    [[nodiscard]] bool IsFull() const { return Live == Entries.size(); }
    [[nodiscard]] std::size_t Capacity() const { return Entries.size(); }
    [[nodiscard]] std::size_t DroppedCount() const { return Dropped; }

    void Clear()
    {
        Next = 0;
        Live = 0;
        Dropped = 0;
    }

private:
    // Of the entry `offset` after the oldest.
    [[nodiscard]] std::size_t SlotOf(std::size_t offset) const
    {
        return (Next + Entries.size() - Live + offset) % Entries.size();
    }

    std::vector<T> Entries;
    std::size_t Next = 0;
    std::size_t Live = 0;
    std::size_t Dropped = 0;
    // Ever, whatever was cleared since.
    std::uint64_t Pushes = 0;
};
