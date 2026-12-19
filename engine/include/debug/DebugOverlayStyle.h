#pragma once

// Gives the current ImGui context the debug overlay's font, sizes and colours. Call
// it once, before the font atlas is built. `scale` is from ChooseDebugUiScale.
void ApplyDebugOverlayStyle(int scale);

// What a size written for scale 1 has to be multiplied by: the scale in use.
[[nodiscard]] float DebugUiUnit();
