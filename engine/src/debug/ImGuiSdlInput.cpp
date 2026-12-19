#include <debug/ImGuiSdlInput.h>

#include "ImGuiSdlKeys.h"

#include <platform/WindowTextInput.h>

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cfloat>

namespace
{
constexpr float kShortestFrameSeconds = 1.0e-5f;

void MoveImGuiPointer(SDL_MouseID device, float x, float y)
{
	ImGuiIO& io = ImGui::GetIO();
	io.AddMouseSourceEvent(device == SDL_TOUCH_MOUSEID ? ImGuiMouseSource_TouchScreen : ImGuiMouseSource_Mouse);
	io.AddMousePosEvent(x, y);
}

void PressImGuiButton(const SDL_MouseButtonEvent& event)
{
	const std::optional<ImGuiMouseButton> button = ToImGuiMouseButton(event.button);
	if (!button.has_value())
		return;
	// A press can be the first ImGui hears of the pointer: it opened under a still one.
	MoveImGuiPointer(event.which, event.x, event.y);
	ImGui::GetIO().AddMouseButtonEvent(*button, event.type == SDL_EVENT_MOUSE_BUTTON_DOWN);
}

void TurnImGuiWheel(const SDL_MouseWheelEvent& event)
{
	MoveImGuiPointer(event.which, event.mouse_x, event.mouse_y);
	ImGui::GetIO().AddMouseWheelEvent(-event.x, event.y);
}

void PressImGuiKey(const SDL_KeyboardEvent& event)
{
	ImGuiIO& io = ImGui::GetIO();
	io.AddKeyEvent(ImGuiMod_Ctrl, (event.mod & SDL_KMOD_CTRL) != 0);
	io.AddKeyEvent(ImGuiMod_Shift, (event.mod & SDL_KMOD_SHIFT) != 0);
	io.AddKeyEvent(ImGuiMod_Alt, (event.mod & SDL_KMOD_ALT) != 0);
	io.AddKeyEvent(ImGuiMod_Super, (event.mod & SDL_KMOD_GUI) != 0);
	io.AddKeyEvent(ToImGuiKey(event), event.type == SDL_EVENT_KEY_DOWN);
}

SDL_SystemCursor SystemShapeOf(ImGuiMouseCursor shape)
{
	switch (shape)
	{
	case ImGuiMouseCursor_TextInput:  return SDL_SYSTEM_CURSOR_TEXT;
	case ImGuiMouseCursor_ResizeAll:  return SDL_SYSTEM_CURSOR_MOVE;
	case ImGuiMouseCursor_ResizeNS:   return SDL_SYSTEM_CURSOR_NS_RESIZE;
	case ImGuiMouseCursor_ResizeEW:   return SDL_SYSTEM_CURSOR_EW_RESIZE;
	case ImGuiMouseCursor_ResizeNESW: return SDL_SYSTEM_CURSOR_NESW_RESIZE;
	case ImGuiMouseCursor_ResizeNWSE: return SDL_SYSTEM_CURSOR_NWSE_RESIZE;
	case ImGuiMouseCursor_Hand:       return SDL_SYSTEM_CURSOR_POINTER;
	case ImGuiMouseCursor_Wait:       return SDL_SYSTEM_CURSOR_WAIT;
	case ImGuiMouseCursor_Progress:   return SDL_SYSTEM_CURSOR_PROGRESS;
	case ImGuiMouseCursor_NotAllowed: return SDL_SYSTEM_CURSOR_NOT_ALLOWED;
	default:                          return SDL_SYSTEM_CURSOR_DEFAULT;
	}
}
}

ImGuiSdlInput::ImGuiSdlInput(SDL_Window* window, WindowTextInput& textInput)
	: Window(window)
	, TextInput(textInput)
{
	ImGui::GetIO().BackendFlags |= ImGuiBackendFlags_HasMouseCursors;

	ImGuiPlatformIO& platform = ImGui::GetPlatformIO();
	platform.Platform_ClipboardUserData = this;
	platform.Platform_GetClipboardTextFn = &ImGuiSdlInput::ReadClipboard;
	platform.Platform_SetClipboardTextFn = &ImGuiSdlInput::WriteClipboard;
	// Called only when the field changes, which misses a field focused again after
	// the window was let go; ApplyTextInput reads the same data every frame.
	platform.Platform_SetImeDataFn = nullptr;
}

ImGuiSdlInput::~ImGuiSdlInput()
{
	LetGoOfWindow();
	ImGuiPlatformIO& platform = ImGui::GetPlatformIO();
	platform.Platform_ClipboardUserData = nullptr;
	platform.Platform_GetClipboardTextFn = nullptr;
	platform.Platform_SetClipboardTextFn = nullptr;
}

void ImGuiSdlInput::HandleEvent(const SDL_Event& event)
{
	switch (event.type)
	{
	case SDL_EVENT_MOUSE_MOTION:
		MoveImGuiPointer(event.motion.which, event.motion.x, event.motion.y);
		break;
	case SDL_EVENT_MOUSE_BUTTON_DOWN:
	case SDL_EVENT_MOUSE_BUTTON_UP:
		PressImGuiButton(event.button);
		break;
	case SDL_EVENT_MOUSE_WHEEL:
		TurnImGuiWheel(event.wheel);
		break;
	case SDL_EVENT_KEY_DOWN:
	case SDL_EVENT_KEY_UP:
		PressImGuiKey(event.key);
		break;
	case SDL_EVENT_TEXT_INPUT:
		ImGui::GetIO().AddInputCharactersUTF8(event.text.text);
		break;
	case SDL_EVENT_WINDOW_MOUSE_LEAVE:
		ImGui::GetIO().AddMousePosEvent(-FLT_MAX, -FLT_MAX);
		break;
	case SDL_EVENT_WINDOW_FOCUS_LOST:
		ForgetHeldInput();
		break;
	default:
		break;
	}
}

void ImGuiSdlInput::BeginFrame(const ImGuiFrameDesc& frame)
{
	ImGuiIO& io = ImGui::GetIO();
	io.DisplaySize = ImVec2(static_cast<float>(frame.Window.Width), static_cast<float>(frame.Window.Height));
	if (frame.Window.Width > 0 && frame.Window.Height > 0)
		io.DisplayFramebufferScale = ImVec2(static_cast<float>(frame.Target.Width) / io.DisplaySize.x,
		                                    static_cast<float>(frame.Target.Height) / io.DisplaySize.y);
	// ImGui refuses a frame that took no time.
	io.DeltaTime = std::max(frame.DeltaSeconds, kShortestFrameSeconds);
	ImGui::NewFrame();
}

void ImGuiSdlInput::ApplyPointerShapeAndTextInput()
{
	ApplyPointerShape();
	ApplyTextInput();
}

void ImGuiSdlInput::ForgetHeldInput()
{
	ImGuiIO& io = ImGui::GetIO();
	io.ClearEventsQueue();
	io.ClearInputKeys();
	io.ClearInputMouse();
}

void ImGuiSdlInput::LetGoOfWindow()
{
	ForgetHeldInput();
	ImGui::ClearActiveID();
	if (ImGui::GetCurrentContext()->OpenPopupStack.Size > 0)
		ImGui::ClosePopupToLevel(0, true);
	TextInput.Release(Window, TextInputHolder::DebugOverlay);
	RestorePointerShape();
}

const char* ImGuiSdlInput::ReadClipboard(ImGuiContext* context)
{
	auto* const self = static_cast<ImGuiSdlInput*>(context->PlatformIO.Platform_ClipboardUserData);
	char* const text = SDL_GetClipboardText();
	self->ClipboardText = text != nullptr ? text : "";
	SDL_free(text);
	return self->ClipboardText.c_str();
}

void ImGuiSdlInput::WriteClipboard(ImGuiContext*, const char* text)
{
	SDL_SetClipboardText(text);
}

void ImGuiSdlInput::ApplyPointerShape()
{
	if (Window == nullptr)
		return;
	SDL_Cursor* const wanted = Cursors.CursorOf(SystemShapeOf(ImGui::GetMouseCursor()));
	SDL_Cursor* const shown = SDL_GetCursor();
	if (wanted == nullptr || wanted == shown)
		return;
	if (ShapeBeforeImGui == nullptr)
		ShapeBeforeImGui = shown;
	SDL_SetCursor(wanted);
}

void ImGuiSdlInput::RestorePointerShape()
{
	if (ShapeBeforeImGui == nullptr)
		return;
	SDL_SetCursor(ShapeBeforeImGui);
	ShapeBeforeImGui = nullptr;
}

void ImGuiSdlInput::ApplyTextInput()
{
	const ImGuiPlatformImeData& field = ImGui::GetCurrentContext()->PlatformImeData;
	if (!field.WantVisible)
	{
		TextInput.Release(Window, TextInputHolder::DebugOverlay);
		return;
	}
	const SDL_Rect caret{
		static_cast<int>(field.InputPos.x),
		static_cast<int>(field.InputPos.y),
		1,
		static_cast<int>(field.InputLineHeight),
	};
	TextInput.Hold(Window, TextInputHolder::DebugOverlay, caret);
}
