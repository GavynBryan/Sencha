#pragma once

// The look of one debug overlay window: what stands between ImGui::Begin and the
// panel's contents. `label` is ImGui's, and `number` is shown on the title strip.

// A metal frame with a title strip, around dark glass. Corner brackets mark the
// focused window. The close button clears `open`. False if collapsed; call End all
// the same.
[[nodiscard]] bool BeginInteractiveWindow(const char* label, int number, bool* open);
void EndInteractiveWindow();

// For a window kept on screen while playing: no metal, and the game shows through.
// Takes no input. False if collapsed; call End all the same.
[[nodiscard]] bool BeginPassiveWindow(const char* label, int number);
void EndPassiveWindow();
