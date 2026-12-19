#include <debug/DebugOverlayInput.h>

#include <debug/DebugService.h>
#include <debug/DebugWindowSet.h>
#include <debug/ImGuiSdlInput.h>

#include <SDL3/SDL_events.h>
#include <imgui.h>

#include <utility>

namespace
{
bool IsOverlayTogglePress(const SDL_Event& event)
{
	return event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.scancode == SDL_SCANCODE_GRAVE;
}

bool IsPointerKeyboardOrTextEvent(const SDL_Event& event)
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

DebugOverlayInput::DebugOverlayInput(DebugService& debug, const DebugWindowSet& windows, ImGuiSdlInput& imguiInput)
	: Debug(debug)
	, Windows(windows)
	, ImGuiInput(imguiInput)
{
}

DebugOverlayMode DebugOverlayInput::Mode() const
{
	if (Debug.IsOpen())
		return DebugOverlayMode::Interactive;
	return Windows.ShowsAny(DebugOverlayMode::Passive) ? DebugOverlayMode::Passive : DebugOverlayMode::Hidden;
}

bool DebugOverlayInput::HandleEvent(const SDL_Event& event)
{
	// A console command can have closed the overlay since the last event.
	EndInteractionIfInputStopped();

	if (IsOverlayTogglePress(event))
	{
		Debug.Toggle();
		EndInteractionIfInputStopped();
		DropsTextThisPump = true;
		return true;
	}
	if (DropsTextThisPump && event.type == SDL_EVENT_TEXT_INPUT)
		return true;
	if (!TakesInput(Mode()))
		return false;

	ImGuiInput.HandleEvent(event);
	return IsPointerKeyboardOrTextEvent(event);
}

bool DebugOverlayInput::HandleBack(bool windowHasFocus)
{
	if (!windowHasFocus || !TakesInput(Mode()))
		return false;
	if (ImGuiInput.IsPopupOpen())
	{
		ImGuiInput.CloseInnermostPopup();
		return true;
	}
	Debug.Close();
	EndInteractionIfInputStopped();
	return true;
}

void DebugOverlayInput::EndPointerGesture()
{
	ImGuiInput.ForgetHeldInput();
}

void DebugOverlayInput::EndEventPump()
{
	DropsTextThisPump = false;
	EndInteractionIfInputStopped();
}

void DebugOverlayInput::SetOnClosed(std::function<void()> onClosed)
{
	OnClosed = std::move(onClosed);
}

bool DebugOverlayInput::BeginFrame(const ImGuiFrameDesc& frame)
{
	// Something other than an event can have closed the overlay since the last one.
	EndInteractionIfInputStopped();
	if (Mode() == DebugOverlayMode::Hidden)
		return false;
	ImGuiInput.BeginFrame(frame);
	return true;
}

void DebugOverlayInput::EndFrame()
{
	ImGui::Render();
	if (TakesInput(Mode()))
		ImGuiInput.ApplyPointerShapeAndTextInput();
}

void DebugOverlayInput::EndInteractionIfInputStopped()
{
	const bool takesInput = TakesInput(Mode());
	const bool closed = TookInputAtLastCheck && !takesInput;
	TookInputAtLastCheck = takesInput;
	if (!closed)
		return;
	ImGuiInput.EndInteraction();
	if (OnClosed)
		OnClosed();
}
