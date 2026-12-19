#pragma once

#include <graphics/RenderExtent.h>
#include <platform/SystemCursors.h>
#include <platform/WindowTypes.h>

#include <string>

union SDL_Event;
struct SDL_Cursor;
struct SDL_Window;
struct ImGuiContext;

class WindowTextInput;

// What ImGui has to know about the frame it is about to lay out.
struct ImGuiFrameDesc
{
	// In window points, which is also what pointer positions are in.
	WindowExtent Window;
	// In pixels.
	RenderExtent Target;
	float DeltaSeconds = 0.0f;
};

// Dear ImGui's link to the platform: one window's events in; the clipboard, the
// pointer's shape and text input out. Works on the current ImGui context, which
// must outlive it.
class ImGuiSdlInput
{
public:
	// A null window has events and frames, but no pointer shape or text input.
	ImGuiSdlInput(SDL_Window* window, WindowTextInput& textInput);
	~ImGuiSdlInput();

	ImGuiSdlInput(const ImGuiSdlInput&) = delete;
	ImGuiSdlInput& operator=(const ImGuiSdlInput&) = delete;

	void HandleEvent(const SDL_Event& event);

	void BeginFrame(const ImGuiFrameDesc& frame);
	// Gives the window the pointer shape and the text input the finished frame
	// asked for. Only for a frame the person can interact with.
	void ApplyPointerShapeAndTextInput();

	// Every key and button counts as up, and input not yet read is dropped: the
	// releases are going somewhere else.
	void ForgetHeldInput();
	// Also ends whatever the person was in the middle of, and gives the window
	// its pointer shape and text input back.
	void LetGoOfWindow();

private:
	static const char* ReadClipboard(ImGuiContext* context);
	static void WriteClipboard(ImGuiContext* context, const char* text);

	void ApplyPointerShape();
	void ApplyTextInput();
	void RestorePointerShape();

	SDL_Window* Window;
	WindowTextInput& TextInput;
	SystemCursors Cursors;
	// The shape the window had before ImGui first changed it; null while it has not.
	SDL_Cursor* ShapeBeforeImGui = nullptr;
	// ImGui reads the clipboard through a pointer that must stay valid.
	std::string ClipboardText;
};
