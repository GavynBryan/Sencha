#pragma once

#include <math/Vec.h>

#include <string>

struct DebugWindowDesc
{
	// Unique and never changing. The window's rectangle, and whether it is open and
	// pinned, are kept under it.
	std::string Id;
	// Shown to the person. May change from frame to frame.
	std::string Title;
	// In ImGui coordinates at debug.ui.scale 1. Used the first time the window opens.
	Vec2d DefaultSize;
	bool OpenByDefault = false;
};

// One window of the debug overlay. The overlay owns the window itself: its place,
// its close button and its toggle in the toolbar. Derive from this, then register
// it with Engine::AddDebugPanel.
class IDebugPanel
{
public:
	virtual ~IDebugPanel() = default;

	// Called every frame the window or its toggle is drawn.
	[[nodiscard]] virtual DebugWindowDesc Describe() const = 0;
	// ImGui calls for the inside of the window, once a frame while it shows. With
	// nothing to show, draw a line that says why. Must not add a panel: the overlay
	// is going through them.
	virtual void DrawContents() = 0;
	// The overlay opened, by any route. Comes before that frame's DrawContents,
	// and also to a panel whose window is closed.
	virtual void OnOverlayOpened() {}
};
