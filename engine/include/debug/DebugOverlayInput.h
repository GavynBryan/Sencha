#pragma once

#include <cstdint>

union SDL_Event;

class DebugService;
class ImGuiSdlInput;

enum class DebugOverlayMode : std::uint8_t
{
	// Nothing is drawn and ImGui hears nothing.
	Hidden,
	// The overlay is drawn and the window's pointer, keys and text are its own.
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

	// True claims the event, hiding it from every surface below the overlay.
	[[nodiscard]] bool HandleEvent(const SDL_Event& event);
	// A press the overlay took will never be released to it: its window went away.
	void EndPointerGesture();
	// Every event of this frame has been offered.
	void EndEventPump();

private:
	void FollowMode();

	DebugService& Debug;
	ImGuiSdlInput& ImGuiInput;
	// The mode ImGui was last brought in line with.
	DebugOverlayMode FollowedMode = DebugOverlayMode::Hidden;
	// The character the toggle key types arrives after the press, in the same pump.
	bool DropsTextThisPump = false;
};
