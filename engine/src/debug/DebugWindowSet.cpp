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
	AddedIds.emplace(id);
	LayoutById.try_emplace(std::string(id), DebugWindowLayout{ .Open = open });
}

DebugWindowLayout& DebugWindowSet::LayoutOf(std::string_view id)
{
	return LayoutById.try_emplace(std::string(id)).first->second;
}

bool DebugWindowSet::Shows(std::string_view id, DebugOverlayMode mode) const
{
	return AddedIds.contains(id) && ShowsWindow(LayoutById.find(id)->second, mode);
}

bool DebugWindowSet::ShowsAny(DebugOverlayMode mode) const
{
	return std::ranges::any_of(AddedIds, [&](const std::string& id) { return Shows(id, mode); });
}
