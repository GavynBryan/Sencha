#include "ImGuiSdlKeys.h"

#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_scancode.h>

namespace
{
// Keys both libraries number in the same order, so a key is its place in the run.
struct KeyRun
{
	SDL_Keycode First;
	SDL_Keycode Last;
	ImGuiKey FirstKey;
};

constexpr KeyRun kKeyRuns[] = {
	{ SDLK_A, SDLK_Z, ImGuiKey_A },
	{ SDLK_0, SDLK_9, ImGuiKey_0 },
	{ SDLK_F1, SDLK_F12, ImGuiKey_F1 },
	{ SDLK_F13, SDLK_F24, ImGuiKey_F13 },
	{ SDLK_KP_1, SDLK_KP_9, ImGuiKey_Keypad1 },
};

struct LabelledKey
{
	SDL_Keycode Label;
	ImGuiKey Key;
};

constexpr LabelledKey kLabelledKeys[] = {
	{ SDLK_TAB, ImGuiKey_Tab },
	{ SDLK_LEFT, ImGuiKey_LeftArrow },
	{ SDLK_RIGHT, ImGuiKey_RightArrow },
	{ SDLK_UP, ImGuiKey_UpArrow },
	{ SDLK_DOWN, ImGuiKey_DownArrow },
	{ SDLK_PAGEUP, ImGuiKey_PageUp },
	{ SDLK_PAGEDOWN, ImGuiKey_PageDown },
	{ SDLK_HOME, ImGuiKey_Home },
	{ SDLK_END, ImGuiKey_End },
	{ SDLK_INSERT, ImGuiKey_Insert },
	{ SDLK_DELETE, ImGuiKey_Delete },
	{ SDLK_BACKSPACE, ImGuiKey_Backspace },
	{ SDLK_SPACE, ImGuiKey_Space },
	{ SDLK_RETURN, ImGuiKey_Enter },
	{ SDLK_ESCAPE, ImGuiKey_Escape },
	{ SDLK_CAPSLOCK, ImGuiKey_CapsLock },
	{ SDLK_SCROLLLOCK, ImGuiKey_ScrollLock },
	{ SDLK_NUMLOCKCLEAR, ImGuiKey_NumLock },
	{ SDLK_PRINTSCREEN, ImGuiKey_PrintScreen },
	{ SDLK_PAUSE, ImGuiKey_Pause },
	{ SDLK_APPLICATION, ImGuiKey_Menu },
	{ SDLK_AC_BACK, ImGuiKey_AppBack },
	{ SDLK_AC_FORWARD, ImGuiKey_AppForward },

	{ SDLK_LCTRL, ImGuiKey_LeftCtrl },
	{ SDLK_LSHIFT, ImGuiKey_LeftShift },
	{ SDLK_LALT, ImGuiKey_LeftAlt },
	{ SDLK_LGUI, ImGuiKey_LeftSuper },
	{ SDLK_RCTRL, ImGuiKey_RightCtrl },
	{ SDLK_RSHIFT, ImGuiKey_RightShift },
	{ SDLK_RALT, ImGuiKey_RightAlt },
	{ SDLK_RGUI, ImGuiKey_RightSuper },

	// SDL numbers keypad 0 after 9, so it is not in the run above.
	{ SDLK_KP_0, ImGuiKey_Keypad0 },
	{ SDLK_KP_PERIOD, ImGuiKey_KeypadDecimal },
	{ SDLK_KP_DIVIDE, ImGuiKey_KeypadDivide },
	{ SDLK_KP_MULTIPLY, ImGuiKey_KeypadMultiply },
	{ SDLK_KP_MINUS, ImGuiKey_KeypadSubtract },
	{ SDLK_KP_PLUS, ImGuiKey_KeypadAdd },
	{ SDLK_KP_ENTER, ImGuiKey_KeypadEnter },
	{ SDLK_KP_EQUALS, ImGuiKey_KeypadEqual },
};

// Punctuation ImGui names after its place on a US keyboard, not its label.
struct PlacedKey
{
	SDL_Scancode Place;
	ImGuiKey Key;
};

constexpr PlacedKey kPlacedKeys[] = {
	{ SDL_SCANCODE_GRAVE, ImGuiKey_GraveAccent },
	{ SDL_SCANCODE_MINUS, ImGuiKey_Minus },
	{ SDL_SCANCODE_EQUALS, ImGuiKey_Equal },
	{ SDL_SCANCODE_LEFTBRACKET, ImGuiKey_LeftBracket },
	{ SDL_SCANCODE_RIGHTBRACKET, ImGuiKey_RightBracket },
	{ SDL_SCANCODE_BACKSLASH, ImGuiKey_Backslash },
	{ SDL_SCANCODE_NONUSBACKSLASH, ImGuiKey_Oem102 },
	{ SDL_SCANCODE_SEMICOLON, ImGuiKey_Semicolon },
	{ SDL_SCANCODE_APOSTROPHE, ImGuiKey_Apostrophe },
	{ SDL_SCANCODE_COMMA, ImGuiKey_Comma },
	{ SDL_SCANCODE_PERIOD, ImGuiKey_Period },
	{ SDL_SCANCODE_SLASH, ImGuiKey_Slash },
};
}

ImGuiKey ToImGuiKey(const SDL_KeyboardEvent& press)
{
	// By label first, so Ctrl+Z is the key marked Z on every layout.
	for (const KeyRun& run : kKeyRuns)
		if (press.key >= run.First && press.key <= run.Last)
			return static_cast<ImGuiKey>(run.FirstKey + static_cast<int>(press.key - run.First));
	for (const LabelledKey& labelled : kLabelledKeys)
		if (labelled.Label == press.key)
			return labelled.Key;
	for (const PlacedKey& placed : kPlacedKeys)
		if (placed.Place == press.scancode)
			return placed.Key;
	return ImGuiKey_None;
}

std::optional<ImGuiMouseButton> ToImGuiMouseButton(std::uint8_t sdlButton)
{
	switch (sdlButton)
	{
	case SDL_BUTTON_LEFT:   return ImGuiMouseButton_Left;
	case SDL_BUTTON_RIGHT:  return ImGuiMouseButton_Right;
	case SDL_BUTTON_MIDDLE: return ImGuiMouseButton_Middle;
	// ImGui counts the two side buttons but does not name them.
	case SDL_BUTTON_X1:     return 3;
	case SDL_BUTTON_X2:     return 4;
	default:                return std::nullopt;
	}
}
