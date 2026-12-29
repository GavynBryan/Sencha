#include <abilities/AbilityPressBuffer.h>

#include <algorithm>

AbilityPress* AbilityPressBuffer::Find(std::uint8_t action)
{
    AbilityPress* const end = Entries + Count;
    AbilityPress* const found = std::ranges::find(Entries, end, action, &AbilityPress::Action);
    return found != end ? found : nullptr;
}

void AbilityPressBuffer::Keep(const AbilityPress& press)
{
    Forget(press.Action);
    if (Count == kAbilityPressBufferCapacity)
        Forget(Entries[0].Action);
    Entries[Count++] = press;
}

void AbilityPressBuffer::Forget(std::uint8_t action)
{
    if (AbilityPress* const found = Find(action))
    {
        std::copy(found + 1, Entries + Count, found);
        --Count;
    }
}
