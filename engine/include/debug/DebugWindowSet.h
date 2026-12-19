#pragma once

#include <debug/DebugOverlayMode.h>

#include <functional>
#include <map>
#include <string>
#include <string_view>

struct DebugWindowFlags
{
	bool Open = false;
	// "Keep on screen while playing" in the window's menu: while open, it is drawn
	// after the overlay closes too.
	bool Pinned = false;
};

// Which of the debug overlay's windows are open and which are pinned, by window
// id. A window that is closed keeps its pin for when it opens again.
class DebugWindowSet
{
public:
	// A window the set already has keeps its flags.
	void AddWindow(std::string_view id, bool open);

	// Adds the window, closed, if it is not in the set yet. The reference stays
	// valid for as long as the set does.
	[[nodiscard]] DebugWindowFlags& FlagsOf(std::string_view id);

	// False for a window that is not in the set.
	[[nodiscard]] bool Shows(std::string_view id, DebugOverlayMode mode) const;
	[[nodiscard]] bool ShowsAny(DebugOverlayMode mode) const;

private:
	std::map<std::string, DebugWindowFlags, std::less<>> Windows;
};
