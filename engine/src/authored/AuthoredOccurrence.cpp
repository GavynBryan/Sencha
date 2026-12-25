#include <authored/AuthoredOccurrence.h>

#include <cassert>

HeldOccurrence::HeldOccurrence(const HeldOccurrence& other)
    : Pool(other.Pool)
    , Slot(other.Slot)
{
    if (Pool != nullptr)
        ++Pool->Slots[Slot].Holders;
}

void HeldOccurrence::Reset()
{
    if (Pool == nullptr)
        return;
    if (--Pool->Slots[Slot].Holders == 0)
        Pool->Free.push_back(Slot);
    Pool = nullptr;
}

const AuthoredOccurrence& HeldOccurrence::operator*() const
{
    assert(Pool != nullptr && "an empty HeldOccurrence was read");
    return Pool->Slots[Slot].Occurrence;
}

AuthoredOccurrencePool::~AuthoredOccurrencePool()
{
    assert(InUse() == 0 && "an occurrence is still held as its dispatcher ends");
}

HeldOccurrence AuthoredOccurrencePool::Claim()
{
    std::uint32_t slot = static_cast<std::uint32_t>(Slots.size());
    if (Free.empty())
    {
        Slots.emplace_back();
    }
    else
    {
        slot = Free.back();
        Free.pop_back();
    }
    Slots[slot].Holders = 1;
    return HeldOccurrence(*this, slot);
}

AuthoredOccurrence& AuthoredOccurrencePool::Writable(const HeldOccurrence& held)
{
    assert(held.Pool == this && Slots[held.Slot].Holders == 1 && "an occurrence others hold is not rewritten");
    return Slots[held.Slot].Occurrence;
}
