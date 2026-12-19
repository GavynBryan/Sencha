#pragma once

// Gives the current ImGui context the debug overlay's font, sizes and colours. Call
// it once, before the font atlas is built. `scale` is from ChooseDebugUiScale.
void ApplyDebugOverlayStyle(int scale);

// How many ImGui units one unit of a size written for scale 1 takes.
[[nodiscard]] float DebugUiUnit();
