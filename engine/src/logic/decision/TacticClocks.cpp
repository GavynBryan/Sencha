#include <logic/decision/TacticClocks.h>

#include <algorithm>

void TacticClocks::Advance(float elapsed)
{
    for (Clock& clock : Clocks)
        clock.SinceEnded = std::min(clock.SinceEnded + elapsed, kNeverSeconds);
}

void TacticClocks::Begin(std::span<const GameplayTagId> tags)
{
    for (const GameplayTagId tag : tags)
    {
        Clock* clock = std::ranges::find(Clocks, tag, &Clock::Tag);
        if (clock == std::end(Clocks))
        {
            // One that never ran, or another profile's that ended longest ago.
            clock = std::ranges::max_element(Clocks, {}, [](const Clock& kept) { return kept.Running ? -1.0f : kept.SinceEnded; });
            *clock = { .Tag = tag };
        }
        clock->Running = true;
    }
}

void TacticClocks::End()
{
    for (Clock& clock : Clocks)
        if (clock.Running)
        {
            clock.SinceEnded = 0.0f;
            clock.Running = false;
        }
}

void TacticClocks::Withdraw()
{
    for (Clock& clock : Clocks)
        clock.Running = false;
}

float TacticClocks::SecondsSince(GameplayTagId tag) const
{
    const Clock* clock = std::ranges::find(Clocks, tag, &Clock::Tag);
    return clock != std::end(Clocks) && tag.IsValid() && !clock->Running ? clock->SinceEnded : kNeverSeconds;
}

bool TacticClocks::IsRunning(GameplayTagId tag) const
{
    return std::ranges::any_of(Clocks, [&](const Clock& clock) { return clock.Running && clock.Tag == tag; });
}

bool TacticClocks::RanUntilNow(GameplayTagId tag) const
{
    return IsRunning(tag) || SecondsSince(tag) == 0.0f;
}
