#pragma once

#include <debug/DebugWindowSet.h>

// The metal bar across the top of the display: a toggle for each debug window, and
// whether the game is paused or live. Toggles that do not fit in one row start
// another.
class DebugOverlayToolbar
{
public:
	// Each frame: Begin, then DrawToggle for every window, then End.
	void Begin(bool gamePaused);
	// True when pressed. `label` is an ImGui label. The window's flags only change how
	// the toggle looks: the caller opens or closes the window.
	[[nodiscard]] bool DrawToggle(const char* label, const DebugWindowFlags& window);
	void End();

	// As last drawn, so a frame late when the rows change. One row if not drawn yet.
	[[nodiscard]] float Height() const;

private:
	// Zero until drawn.
	float DrawnHeight = 0.0f;
	// Where a row of toggles has to stop, short of the paused or live readout.
	float RowRight = 0.0f;
};
