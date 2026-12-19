#pragma once

#include <math/Vec.h>

#include <string>

struct DebugWindowDesc
{
	// Names the window for good. No other panel may use it, and it must not
	// change: the window's place and whether it is open go by it.
	std::string Id;
	// Shown to the person. May change from frame to frame.
	std::string Title;
	// In window points.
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

	[[nodiscard]] virtual DebugWindowDesc Describe() const = 0;
	// ImGui calls for the inside of the window, once a frame while it shows. With
	// nothing to show, say why. Must not add a panel.
	virtual void DrawContents() = 0;
	// The overlay opened, by any route. Comes before that frame's DrawContents,
	// and also to a panel whose window is closed.
	virtual void OnOverlayOpened() {}
};
