#pragma once

#include <algorithm>
#include <cmath>

inline constexpr int kLargestDebugUiScale = 4;

// How many screen pixels one pixel of the debug overlay's font takes. `requested`
// is debug.ui.scale, where 0 asks for the nearest whole number to the display's
// own scale. Only whole numbers keep a bitmap font sharp.
[[nodiscard]] inline int ChooseDebugUiScale(int requested, float displayScale)
{
	const int scale = requested > 0 ? requested : static_cast<int>(std::lround(displayScale));
	return std::clamp(scale, 1, kLargestDebugUiScale);
}
