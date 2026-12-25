#include "shell/SurfacePlacement.h"

#include <math/geometry/2d/RectPlacement.h>

#include <algorithm>

Rect2d RoomBeside(const Rect2d& area, const Rect2d& over)
{
    const float left = over.Min().X - area.Min().X;
    const float right = area.Max().X - over.Max().X;
    const float room = std::max(left, right);
    if (!over.Overlaps(area) || room < area.Width() * 0.5f)
        return area;
    return Rect2d(left >= right ? area.Min().X : over.Max().X, area.Min().Y, room, area.Height());
}

Rect2d SurfaceLayout::Place(std::string_view key, SurfaceAnchor anchor, const Rect2d& home,
                            std::span<const Rect2d> taken, const Rect2d& bounds, float step)
{
    auto found = Entries.find(key);
    if (found == Entries.end())
        found = Entries.emplace(std::string(key), Entry{}).first;
    Entry& entry = found->second;
    if (!entry.Moved && anchor == SurfaceAnchor::Home)
        entry.Rect.Position = home.Position;
    else if (!entry.Moved && !entry.Showing)
        entry.Rect = FindFreePlace(home, taken, bounds, step);
    entry.Showing = true;
    if (!entry.Resized)
        entry.Rect.Size = home.Size;
    entry.Rect = MovedInside(entry.Rect, bounds);
    return entry.Rect;
}

void SurfaceLayout::Hide(std::string_view key)
{
    const auto found = Entries.find(key);
    if (found == Entries.end())
        return;
    if (found->second.Moved || found->second.Resized)
        found->second.Showing = false;
    else
        Entries.erase(found);
    if (PressedKey == key)
        Now = Phase::Resting;
}

void SurfaceLayout::PressHeader(std::string key, Vec2d pointer)
{
    if (!Entries.contains(key))
        return;
    Now = Phase::PressedHeader;
    PressedKey = std::move(key);
    PressedAt = pointer;
}

void SurfaceLayout::PressCorner(std::string key, Vec2d pointer)
{
    if (!Entries.contains(key))
        return;
    Now = Phase::PressedCorner;
    PressedKey = std::move(key);
    PressedAt = pointer;
}

void SurfaceLayout::Drag(Vec2d pointer, const Rect2d& bounds, Vec2d minimum)
{
    const auto found = Entries.find(PressedKey);
    if (Now == Phase::Resting || found == Entries.end())
        return;
    Entry& entry = found->second;
    if (Now == Phase::PressedHeader || Now == Phase::PressedCorner)
    {
        RectAtPress = entry.Rect;
        Now = Now == Phase::PressedHeader ? Phase::Moving : Phase::Sizing;
    }
    const Vec2d travel = pointer - PressedAt;
    if (Now == Phase::Moving)
    {
        entry.Rect = Rect2d(RectAtPress.Position + ClampOffsetInside(travel, RectAtPress, bounds), RectAtPress.Size);
        entry.Moved = true;
        return;
    }
    const Vec2d room = bounds.Max() - RectAtPress.Position;
    entry.Rect.Size = Vec2d(std::clamp(RectAtPress.Width() + travel.X, minimum.X, std::max(minimum.X, room.X)),
                            std::clamp(RectAtPress.Height() + travel.Y, minimum.Y, std::max(minimum.Y, room.Y)));
    entry.Resized = true;
}

void SurfaceLayout::Drop()
{
    Now = Phase::Resting;
}

void SurfaceLayout::Reset(std::string_view key)
{
    const auto found = Entries.find(key);
    if (found == Entries.end())
        return;
    found->second.Moved = false;
    found->second.Resized = false;
    found->second.Showing = false;
    if (PressedKey == key)
        Now = Phase::Resting;
}

bool SurfaceLayout::Sized(std::string_view key) const
{
    const auto found = Entries.find(key);
    return found != Entries.end() && found->second.Resized;
}

OpeningToward OpenTowardRoom(const Rect2d& anchor, Vec2d window)
{
    return { .Left = anchor.Center().X > window.X * 0.5f, .Up = anchor.Center().Y > window.Y * 0.5f };
}
