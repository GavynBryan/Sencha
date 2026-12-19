#include <debug/DebugWindowSet.h>

#include <algorithm>

namespace
{
bool ShowsWindow(const DebugWindowFlags& window, DebugOverlayMode mode)
{
	switch (mode)
	{
	case DebugOverlayMode::Hidden:      return false;
	case DebugOverlayMode::Passive:     return window.Open && window.Pinned;
	case DebugOverlayMode::Interactive: return window.Open;
	}
	return false;
}
}

DebugWindowFlags& DebugWindowSet::FlagsOf(std::string_view id)
{
	const auto found = Windows.find(id);
	if (found != Windows.end())
		return found->second;
	return Windows.emplace(std::string(id), DebugWindowFlags{}).first->second;
}

bool DebugWindowSet::Shows(std::string_view id, DebugOverlayMode mode) const
{
	const auto found = Windows.find(id);
	return found != Windows.end() && ShowsWindow(found->second, mode);
}

bool DebugWindowSet::ShowsAny(DebugOverlayMode mode) const
{
	return std::ranges::any_of(Windows, [mode](const auto& window) { return ShowsWindow(window.second, mode); });
}
