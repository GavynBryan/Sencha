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
    { IconId::Box, "box" },
    { IconId::Plane, "plane" },
    { IconId::Cylinder, "cylinder" },
    { IconId::Light, "light" },
    { IconId::LightBulb, "light-bulb" },
    { IconId::LightSpot, "light-spot" },
    { IconId::Particles, "particles" },
    { IconId::Flag, "flag" },
    { IconId::Pawn, "pawn" },
    { IconId::Empty, "empty" },
    { IconId::Camera, "camera" },
    { IconId::World, "world" },
    { IconId::Local, "local" },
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
static_assert(std::size(kIcons) + 1 == static_cast<std::size_t>(IconId::Count), "every icon but None has a name");
} // namespace

std::string_view IconName(IconId id)
{
    const auto found = std::ranges::find(kIcons, id, &NamedIcon::Id);
    return found != std::end(kIcons) ? found->Name : std::string_view{};
}

IconId IconByName(std::string_view name)
{
    const auto found = std::ranges::find(kIcons, name, &NamedIcon::Name);
    return found != std::end(kIcons) ? found->Id : IconId::None;
}
