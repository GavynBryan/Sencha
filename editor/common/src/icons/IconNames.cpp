#include "icons/IconNames.h"

#include <algorithm>
#include <iterator>

namespace
{
struct NamedIcon
{
    IconId Id;
    std::string_view Name;
};

constexpr NamedIcon kIcons[] = {
    { IconId::Pointer, "pointer" },
    { IconId::Move, "move" },
    { IconId::Rotate, "rotate" },
    { IconId::Scale, "scale" },
    { IconId::Resize, "resize" },
    { IconId::Pivot, "pivot" },
    { IconId::Anchor, "anchor" },
    { IconId::Chain, "chain" },
    { IconId::Spline, "spline" },
    { IconId::World, "world" },
    { IconId::Local, "local" },
    { IconId::Box, "box" },
    { IconId::Plane, "plane" },
    { IconId::Cylinder, "cylinder" },
    { IconId::Light, "light" },
    { IconId::LightBulb, "light-bulb" },
    { IconId::LightSpot, "light-spot" },
    { IconId::Particles, "particles" },
    { IconId::Reflection, "reflection" },
    { IconId::Flag, "flag" },
    { IconId::Pawn, "pawn" },
    { IconId::Empty, "empty" },
    { IconId::Camera, "camera" },
    { IconId::Grid, "grid" },
    { IconId::GridFrame, "grid-frame" },
    { IconId::Snap, "snap" },
    { IconId::ZoneBounds, "zone-bounds" },
    { IconId::Play, "play" },
    { IconId::Stop, "stop" },
    { IconId::Hammer, "hammer" },
    { IconId::Cancel, "cancel" },
    { IconId::Check, "check" },
    { IconId::Folder, "folder" },
    { IconId::Search, "search" },
    { IconId::Refresh, "refresh" },
    { IconId::ChevronDown, "chevron-down" },
    { IconId::Add, "add" },
    { IconId::Delete, "delete" },
    { IconId::Eye, "eye" },
    { IconId::EyeOff, "eye-off" },
    { IconId::Lock, "lock" },
    { IconId::Unlock, "unlock" },
    { IconId::Cut, "cut" },
    { IconId::Carve, "carve" },
    { IconId::Clip, "clip" },
    { IconId::ClipFront, "clip-front" },
    { IconId::ClipBack, "clip-back" },
    { IconId::ClipSplit, "clip-split" },
    { IconId::ClipCap, "clip-cap" },
    { IconId::Material, "material" },
    { IconId::Texture, "texture" },
    { IconId::Data, "data" },
    { IconId::Model, "model" },
    { IconId::Document, "document" },
    { IconId::File, "file" },
    { IconId::ModeObject, "mode-object" },
    { IconId::ModeVertex, "mode-vertex" },
    { IconId::ModeEdge, "mode-edge" },
    { IconId::ModeFace, "mode-face" },
    { IconId::WindowMinimize, "window-minimize" },
    { IconId::WindowMaximize, "window-maximize" },
    { IconId::WindowRestore, "window-restore" },
    { IconId::WindowClose, "window-close" },
};

// The table is the enum in its own order and no two icons share a name, so a name left out, repeated
// or put elsewhere does not compile.
constexpr bool IsInEnumOrder()
{
    for (std::size_t index = 0; index < std::size(kIcons); ++index)
    {
        if (kIcons[index].Id != static_cast<IconId>(index + 1) || kIcons[index].Name.empty())
            return false;
        for (std::size_t other = 0; other < index; ++other)
            if (kIcons[other].Name == kIcons[index].Name)
                return false;
    }
    return std::size(kIcons) + 1 == static_cast<std::size_t>(IconId::Count);
}
static_assert(IsInEnumOrder(), "every icon but None has its own name, in the order of IconId");
} // namespace

std::string_view IconName(IconId id)
{
    const std::size_t index = static_cast<std::size_t>(id);
    return index >= 1 && index <= std::size(kIcons) ? kIcons[index - 1].Name : std::string_view{};
}

IconId IconByName(std::string_view name)
{
    const auto found = std::ranges::find(kIcons, name, &NamedIcon::Name);
    return found != std::end(kIcons) ? found->Id : IconId::None;
}
