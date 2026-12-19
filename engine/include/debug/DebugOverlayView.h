#pragma once

#include <debug/DebugOverlayMode.h>
#include <debug/DebugWindowSet.h>
#include <debug/IDebugPanel.h>
#include <math/geometry/2d/Rect2d.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

class DebugService;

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
	explicit DebugOverlayView(const DebugService& debug);

	void AddPanel(std::unique_ptr<IDebugPanel> panel);

	[[nodiscard]] DebugWindowSet& Windows() { return WindowSet; }

	void Draw(const DebugOverlayFrame& frame);

private:
	struct PanelWindow
	{
		std::unique_ptr<IDebugPanel> Panel;
		// Where it was last drawn, and the screen it was on. None until it is.
		std::optional<Rect2d> Place;
		Rect2d Screen;
		// Its toolbar toggle was pressed and it has not been drawn since.
		bool JustOpened = false;
	};

	void TellPanelsOfOpening();

	void DrawToolbar(bool gamePaused);
	void DrawToggle(PanelWindow& window);

	void DrawWindow(PanelWindow& window, DebugOverlayMode mode, const Rect2d& screen);
	void PlaceWindow(const PanelWindow& window, Vec2d defaultSize, DebugOverlayMode mode, const Rect2d& screen) const;
	void DrawWindowMenu(std::string_view id);
	[[nodiscard]] std::vector<Rect2d> PlacesOfOthers(const PanelWindow& window, DebugOverlayMode mode) const;

	const DebugService& Debug;
	DebugWindowSet WindowSet;
	std::vector<PanelWindow> PanelWindows;
	std::uint64_t OpeningsSeen = 0;
};
