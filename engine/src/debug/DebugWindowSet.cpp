#include <debug/DebugWindowSet.h>

#include <algorithm>

namespace
{
bool ShowsWindow(const DebugWindowLayout& window, DebugOverlayMode mode)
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

void DebugWindowSet::AddWindow(std::string_view id, bool open)
{
	Windows.try_emplace(std::string(id), DebugWindowLayout{ .Open = open });
}

DebugWindowLayout& DebugWindowSet::LayoutOf(std::string_view id)
{
	return Windows.try_emplace(std::string(id)).first->second;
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
