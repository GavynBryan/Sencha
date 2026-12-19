#pragma once

#include <debug/DebugOverlayMode.h>

union SDL_Event;

class DebugService;
class DebugWindowSet;
class ImGuiSdlInput;

// Decides which of its window's events the debug overlay takes, and makes ImGui
// let go of the window when the overlay stops taking them (docs/debug/overlay.md).
class DebugOverlayInput
{
public:
	DebugOverlayInput(DebugService& debug, const DebugWindowSet& windows, ImGuiSdlInput& imguiInput);

	// Worked out from the debug service and the windows each time, so it is never
	// out of date.
	[[nodiscard]] DebugOverlayMode Mode() const;

	// True claims the event, hiding it from the authored UI and the game below.
	[[nodiscard]] bool HandleEvent(const SDL_Event& event);
	// Takes the Back action, usually Escape, while the overlay is open and its
	// window has focus: closes the innermost popup, or the overlay if none is open.
	[[nodiscard]] bool HandleBack(bool windowHasFocus);
	// The window was hidden or lost focus during a drag, so its release never comes.
	void EndPointerGesture();
	// Call once a frame, after the last of its events.
	void EndEventPump();
	// Call after ImGui::Render. Leaves pointer shape and text input to the game
	// while the overlay takes no input.
	void ApplyPointerShapeAndTextInput();

private:
	void ReleaseInputIfClosed();

	DebugService& Debug;
	const DebugWindowSet& Windows;
	ImGuiSdlInput& ImGuiInput;
	bool TookInputLastSeen = false;
	// Set by the toggle key until the frame's events end: SDL sends the character
	// the key types right after the press, and nobody meant to type it.
	bool DropsTextThisPump = false;
};
