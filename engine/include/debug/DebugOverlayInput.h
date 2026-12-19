#pragma once

#include <debug/DebugOverlayMode.h>

#include <functional>

union SDL_Event;

class DebugService;
class DebugWindowSet;
class ImGuiSdlInput;
struct ImGuiFrameDesc;

// Decides which of the application window's events the debug overlay takes. When it
// stops taking them, clears what ImGui still holds down, edits or has open
// (docs/debug/overlay.md).
class DebugOverlayInput
{
public:
	DebugOverlayInput(DebugService& debug, const DebugWindowSet& windows, ImGuiSdlInput& imguiInput);

	// Interactive while the debug service is open, else Passive while an open window
	// is pinned, else Hidden. Worked out each time, so it is never out of date.
	[[nodiscard]] DebugOverlayMode Mode() const;

	// True claims the event, hiding it from the authored UI and the game below.
	[[nodiscard]] bool HandleEvent(const SDL_Event& event);
	// Takes the Back action, usually Escape, while the overlay is open and its
	// window has focus: closes the innermost popup, or the overlay if none is open.
	[[nodiscard]] bool HandleBack(bool windowHasFocus);
	// The window was hidden or lost focus during a drag, so the button's release will
	// not arrive.
	void EndPointerGesture();
	// Call once a frame, after the last of its events.
	void EndEventPump();

	// `onClosed` is called once each time the overlay closes, by any route, and at the
	// latest before ImGui's next frame.
	void SetOnClosed(std::function<void()> onClosed);

	// Starts ImGui's frame. False while the overlay is hidden: then ImGui has no
	// frame and EndFrame must not be called.
	[[nodiscard]] bool BeginFrame(const ImGuiFrameDesc& frame);
	// Leaves what was drawn ready to render. Pointer shape and text input follow
	// ImGui only while the overlay takes input; otherwise they are the game's.
	void EndFrame();

private:
	// Does something only the first time it finds that the overlay stopped taking input.
	void EndInteractionIfInputStopped();

	DebugService& Debug;
	const DebugWindowSet& Windows;
	ImGuiSdlInput& ImGuiInput;
	std::function<void()> OnClosed;
	bool TookInputAtLastCheck = false;
	// Set by the toggle key until the frame's events end: SDL sends the character
	// the key types right after the press, and nobody meant to type it.
	bool DropsTextThisPump = false;
};
