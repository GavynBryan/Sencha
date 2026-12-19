#pragma once

#include <debug/DebugOverlayMode.h>
#include <math/geometry/2d/Rect2d.h>

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>

struct DebugWindowLayout
{
	bool Open = false;
	// "Keep on screen while playing" in the window's menu: while open, it is drawn
	// after the overlay closes too.
	bool Pinned = false;
	// Where it opened or the person put it, in ImGui coordinates at debug.ui.scale 1.
	// None until it first opens.
	std::optional<Rect2d> Rect = std::nullopt;
};

// Which of the debug overlay's windows are open, which are pinned and where each
// stands, by window id. A window that is closed keeps its pin and its place for when
// it opens again. So does one that no panel fills in this run.
class DebugWindowSet
{
public:
	using LayoutsById = std::map<std::string, DebugWindowLayout, std::less<>>;

	// A window the set already has keeps its layout.
	void AddWindow(std::string_view id, bool open);

	// Adds the window, closed, if it is not in the set yet. The reference stays
	// valid for as long as the set does.
	[[nodiscard]] DebugWindowLayout& LayoutOf(std::string_view id);
	[[nodiscard]] const LayoutsById& Layouts() const { return Windows; }

	// False for a window that is not in the set.
	[[nodiscard]] bool Shows(std::string_view id, DebugOverlayMode mode) const;
	[[nodiscard]] bool ShowsAny(DebugOverlayMode mode) const;

private:
	LayoutsById Windows;
};
