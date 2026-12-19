#pragma once

#include <debug/DebugOverlayMode.h>
#include <debug/DebugOverlayToolbar.h>
#include <debug/DebugWindowSet.h>
#include <debug/IDebugPanel.h>
#include <math/geometry/2d/Rect2d.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class DebugService;
class Logger;

struct DebugOverlayFrame
{
	DebugOverlayMode Mode = DebugOverlayMode::Hidden;
	// Whether the world behind the overlay stands still.
	bool GamePaused = false;
};

// Draws the debug overlay's toolbar and one window for each panel, between
// ImGui::NewFrame and ImGui::Render. Needs an ImGui context and no renderer.
class DebugOverlayView
{
public:
	DebugOverlayView(const DebugService& debug, const Logger& log);

	// Refuses, with an error in the log, a panel whose id another panel has.
	void AddPanel(std::unique_ptr<IDebugPanel> panel);

	// DebugOverlayInput reads the set too, as a pinned window keeps the overlay drawing.
	// DebugWindowFile keeps it between runs.
	[[nodiscard]] DebugWindowSet& Windows() { return WindowSet; }

	void Draw(const DebugOverlayFrame& frame);

private:
	struct PanelWindow
	{
		std::unique_ptr<IDebugPanel> Panel;
		std::string Id;
		// Its place in the toolbar, from 1. Shown on the title strip.
		int Number = 0;
		// Where it was last drawn since it opened. None until it has been. An area too
		// small for the window makes this differ from its layout until there is room.
		std::optional<Rect2d> DrawnRect;
		// The area windows could use then.
		Rect2d DrawnInArea;
		// Its toolbar toggle was pressed and it has not been drawn since.
		bool JustOpened = false;
	};

	void TellPanelsOfOpening();

	void DrawToolbar(bool gamePaused);
	void DrawToggle(PanelWindow& window);

	void DrawWindow(PanelWindow& window, DebugOverlayMode mode, const Rect2d& area);
	void DrawInteractiveWindow(PanelWindow& window, const char* label, const Rect2d& area);
	void DrawPassiveWindow(PanelWindow& window, const char* label, const Rect2d& area);
	// Tells ImGui where to put the window it is about to begin, if it is not there already.
	void PlaceWindow(const PanelWindow& window, Vec2d defaultSize, DebugOverlayMode mode, const Rect2d& area);
	// At `wanted`, or beside it if other windows are in the way.
	void PlaceOpeningWindow(const PanelWindow& window, const Rect2d& wanted, DebugOverlayMode mode, const Rect2d& area);
	void DrawWindowMenu(const PanelWindow& window);
	void RememberRect(PanelWindow& window, const Rect2d& drawn, const Rect2d& area);
	[[nodiscard]] std::vector<Rect2d> RectsOfOthers(const PanelWindow& window, DebugOverlayMode mode) const;

	const DebugService& Debug;
	const Logger& Log;
	DebugWindowSet WindowSet;
	std::vector<PanelWindow> PanelWindows;
	DebugOverlayToolbar Toolbar;
	std::uint64_t OpeningsSeen = 0;
};
