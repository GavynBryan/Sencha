#pragma once

#include <debug/DebugOverlayMode.h>
#include <math/geometry/2d/Rect2d.h>

#include <functional>
#include <map>
#include <optional>
#include <set>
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
// it opens again.
class DebugWindowSet
{
public:
	using LayoutsById = std::map<std::string, DebugWindowLayout, std::less<>>;

	// `open` is for a window with no layout yet. One that has a layout keeps it.
	void AddWindow(std::string_view id, bool open);

	// The window need not have been added: an earlier run's layout waits here for a panel
	// that may come later or not at all. Layouts are never removed, so the reference stays
	// valid for as long as the set does.
	[[nodiscard]] DebugWindowLayout& LayoutOf(std::string_view id);
	[[nodiscard]] const LayoutsById& Layouts() const { return LayoutById; }

	// False for a window that has not been added, whatever its layout says.
	[[nodiscard]] bool Shows(std::string_view id, DebugOverlayMode mode) const;
	[[nodiscard]] bool ShowsAny(DebugOverlayMode mode) const;

private:
	LayoutsById LayoutById;
	std::set<std::string, std::less<>> AddedIds;
};
