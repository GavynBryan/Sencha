#pragma once

#include <cstdint>

union SDL_Event;

class DebugService;
class ImGuiSdlInput;

enum class DebugOverlayMode : std::uint8_t
{
	// Nothing is drawn and ImGui hears nothing.
	Hidden,
	// The overlay is drawn and takes the window's pointer, keys and text.
	Interactive,
};

// Decides which of its window's events the debug overlay takes, and makes ImGui
// let go of the window when the overlay stops taking them (docs/debug/overlay.md).
class DebugOverlayInput
{
public:
	DebugOverlayInput(DebugService& debug, ImGuiSdlInput& imguiInput);

	// Worked out from the debug service each time, so it is never out of date.
	[[nodiscard]] DebugOverlayMode Mode() const;

	// True claims the event, hiding it from the authored UI and the game below.
	[[nodiscard]] bool HandleEvent(const SDL_Event& event);
	// Takes the Back action, usually Escape, while the overlay is open and its
	// window has focus: closes the overlay, unless a popup is there to close first.
	[[nodiscard]] bool HandleBack(bool windowHasFocus);
	// The window was hidden or lost focus during a drag, so its release never comes.
	void EndPointerGesture();
	// Call once a frame, after the last of its events.
	void EndEventPump();

private:
	void ReleaseInputIfClosed();

	DebugService& Debug;
	ImGuiSdlInput& ImGuiInput;
	DebugOverlayMode ModeLastSeen = DebugOverlayMode::Hidden;
	// Set by the toggle key until the frame's events end: SDL sends the character
	// the key types right after the press, and nobody meant to type it.
	bool DropsTextThisPump = false;
};
