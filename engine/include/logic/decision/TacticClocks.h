#pragma once

#include <gameplay_tags/GameplayTagId.h>

#include <cstddef>
#include <span>
#include <type_traits>

// The most tags the tactics of one profile may carry between them.
inline constexpr std::size_t kMostTacticTags = 8;
// What a clock reads when no tactic with its tag has ended, or while one runs.
inline constexpr float kNeverSeconds = 1000.0f;

// How long ago an agent's last tactic carrying each tag ended. A running one reads as never, so that a
// tactic which needs a rest is not ruled out by its own start.
struct TacticClocks
{
    struct Clock
    {
        GameplayTagId Tag{};
        float SinceEnded = kNeverSeconds;
        bool Running = false;
    };

    Clock Clocks[kMostTacticTags] = {};

    void Advance(float elapsed);
    void Begin(std::span<const GameplayTagId> tags);
    void End();
    // What began never ran: its clocks go on as if it had not.
    void Withdraw();
    [[nodiscard]] float SecondsSince(GameplayTagId tag) const;
    [[nodiscard]] bool IsRunning(GameplayTagId tag) const;
    // Running, or ended this tick, as when its ability is over because the agent has arrived.
    [[nodiscard]] bool RanUntilNow(GameplayTagId tag) const;
};

static_assert(std::is_trivially_copyable_v<TacticClocks>);
