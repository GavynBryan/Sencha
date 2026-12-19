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

// Connects Dear ImGui to one SDL window. Events go in; what ImGui wants of the
// clipboard, the pointer's shape and text input goes out. Uses the current ImGui
// context, which must be created before this and destroyed after it.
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
	// Call after ImGui::Render, and only while the overlay takes input: otherwise
	// the pointer shape and text input belong to whatever is under it.
	void ApplyPointerShapeAndTextInput();

	// As of the last frame drawn.
	[[nodiscard]] bool IsPopupOpen() const;
	// Closes the innermost popup. Drops input not yet read, so that a key press
	// behind this does not close the next one too.
	void CloseInnermostPopup();

	// For when the releases will not arrive: every key and button counts as up,
	// and input not yet read is dropped.
	void ForgetHeldInput();
	// For when the overlay closes: forgets held input, leaves the active field,
	// closes popups, and gives up the pointer shape and text input.
	void EndInteraction();

private:
	static const char* ReadClipboard(ImGuiContext* context);
	static void WriteClipboard(ImGuiContext* context, const char* text);

	void ApplyPointerShape();
	void ApplyTextInput();
	void RestorePointerShape();

	SDL_Window* Window;
	WindowTextInput& TextInput;
	SystemCursors Cursors;
	// What the pointer looked like before ImGui changed it, and what ImGui
	// changed it to. Both null while ImGui has not.
	SDL_Cursor* ShapeBeforeImGui = nullptr;
	SDL_Cursor* ShapeFromImGui = nullptr;
	// ImGui reads the clipboard through a pointer that must stay valid.
	std::string ClipboardText;
};
