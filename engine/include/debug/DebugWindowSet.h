#pragma once

#include <debug/DebugOverlayMode.h>

#include <functional>
#include <map>
#include <string>
#include <string_view>

struct DebugWindowFlags
{
	bool Open = false;
	// Stays on screen while playing, after the overlay closes.
	bool Pinned = false;
};

// Which of the debug overlay's windows are open and which are pinned, by window
// id. A window that is closed keeps its pin for when it opens again.
class DebugWindowSet
{
public:
	// Adds the window, closed, if it is not in the set yet. The reference stays
	// good while the set lives.
	[[nodiscard]] DebugWindowFlags& FlagsOf(std::string_view id);

	[[nodiscard]] bool Shows(std::string_view id, DebugOverlayMode mode) const;
	[[nodiscard]] bool ShowsAny(DebugOverlayMode mode) const;

private:
	std::map<std::string, DebugWindowFlags, std::less<>> Windows;
};
