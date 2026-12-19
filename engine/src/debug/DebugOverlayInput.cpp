#include <debug/DebugOverlayInput.h>

#include <debug/DebugService.h>
#include <debug/ImGuiSdlInput.h>

#include <SDL3/SDL_events.h>

namespace
{
bool IsOverlayTogglePress(const SDL_Event& event)
{
	return event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.scancode == SDL_SCANCODE_GRAVE;
}

bool IsPointerKeyOrTextEvent(const SDL_Event& event)
{
	switch (event.type)
	{
	case SDL_EVENT_KEY_DOWN:
	case SDL_EVENT_KEY_UP:
	case SDL_EVENT_TEXT_INPUT:
	case SDL_EVENT_TEXT_EDITING:
	case SDL_EVENT_MOUSE_BUTTON_DOWN:
	case SDL_EVENT_MOUSE_BUTTON_UP:
	case SDL_EVENT_MOUSE_MOTION:
	case SDL_EVENT_MOUSE_WHEEL:
		return true;
	default:
		return false;
	}
}
}

DebugOverlayInput::DebugOverlayInput(DebugService& debug, ImGuiSdlInput& imguiInput)
	: Debug(debug)
	, ImGuiInput(imguiInput)
{
}

DebugOverlayMode DebugOverlayInput::Mode() const
{
	return Debug.IsOpen() ? DebugOverlayMode::Interactive : DebugOverlayMode::Hidden;
}

bool DebugOverlayInput::HandleEvent(const SDL_Event& event)
{
	// A console command can have closed the overlay since the last event.
	ReleaseInputIfClosed();

	if (IsOverlayTogglePress(event))
	{
		Debug.Toggle();
		ReleaseInputIfClosed();
		DropsTextThisPump = true;
		return true;
	}
	if (DropsTextThisPump && event.type == SDL_EVENT_TEXT_INPUT)
		return true;
	if (Mode() == DebugOverlayMode::Hidden)
		return false;

	ImGuiInput.HandleEvent(event);
	return IsPointerKeyOrTextEvent(event);
}

bool DebugOverlayInput::HandleBack(bool windowHasFocus)
{
	if (!windowHasFocus || Mode() == DebugOverlayMode::Hidden)
		return false;
	// ImGui closes its own popup when it reads the same key, later this frame.
	if (ImGuiInput.IsPopupOpen())
		return true;
	Debug.Close();
	ReleaseInputIfClosed();
	return true;
}

void DebugOverlayInput::EndPointerGesture()
{
	ImGuiInput.ForgetHeldInput();
}

void DebugOverlayInput::EndEventPump()
{
	DropsTextThisPump = false;
	ReleaseInputIfClosed();
}

void DebugOverlayInput::ReleaseInputIfClosed()
{
	const DebugOverlayMode mode = Mode();
	if (ModeLastSeen == DebugOverlayMode::Interactive && mode != DebugOverlayMode::Interactive)
		ImGuiInput.EndInteraction();
	ModeLastSeen = mode;
}
