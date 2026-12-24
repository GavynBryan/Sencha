#pragma once

#include <string_view>

// Time in a saved form: the ticks that are left, never the tick it ends at. docs/gameplay/saves.md, "Ticks".
inline constexpr std::string_view kRemainingTicks = "remaining_ticks";
