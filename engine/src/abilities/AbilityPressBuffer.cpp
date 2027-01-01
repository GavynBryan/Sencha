#include <abilities/AbilityPressBuffer.h>

#include <algorithm>

AbilityPress* AbilityPressBuffer::Find(std::uint8_t action)
{
    AbilityPress* const end = Entries + Count;
    AbilityPress* const found = std::ranges::find(Entries, end, action, &AbilityPress::Action);
    return found != end ? found : nullptr;
}

std::optional<AbilityPress> AbilityPressBuffer::Keep(const AbilityPress& press)
{
    Forget(press.Action);
    std::optional<AbilityPress> forgotten;
    if (Count == kAbilityPressBufferCapacity)
    {
        forgotten = Entries[0];
        Forget(forgotten->Action);
    }
    Entries[Count++] = press;
    return forgotten;
}

void AbilityPressBuffer::Forget(std::uint8_t action)
{
    if (AbilityPress* const found = Find(action))
    {
        std::copy(found + 1, Entries + Count, found);
        --Count;
    }
}
