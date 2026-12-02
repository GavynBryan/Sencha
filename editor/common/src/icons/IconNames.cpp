#include "icons/IconNames.h"

std::string_view IconName(IconId id)
{
    switch (id)
    {
    case IconId::Pointer: return "pointer";
    case IconId::Move: return "move";
    case IconId::Rotate: return "rotate";
    case IconId::Scale: return "scale";
    case IconId::Resize: return "resize";
    case IconId::Pivot: return "pivot";
    case IconId::Anchor: return "anchor";
    case IconId::Box: return "box";
    case IconId::Plane: return "plane";
    case IconId::Cylinder: return "cylinder";
    case IconId::Light: return "light";
    case IconId::LightBulb: return "light-bulb";
    case IconId::LightSpot: return "light-spot";
    case IconId::Particles: return "particles";
    case IconId::Flag: return "flag";
    case IconId::Pawn: return "pawn";
    case IconId::Empty: return "empty";
    case IconId::Camera: return "camera";
    case IconId::World: return "world";
    case IconId::Local: return "local";
    case IconId::Grid: return "grid";
    case IconId::GridFrame: return "grid-frame";
    case IconId::Snap: return "snap";
    case IconId::ZoneBounds: return "zone-bounds";
    case IconId::Play: return "play";
    case IconId::Stop: return "stop";
    case IconId::Hammer: return "hammer";
    case IconId::Cancel: return "cancel";
    case IconId::Check: return "check";
    case IconId::Folder: return "folder";
    case IconId::Search: return "search";
    case IconId::Refresh: return "refresh";
    case IconId::ChevronDown: return "chevron-down";
    case IconId::Add: return "add";
    case IconId::Delete: return "delete";
    case IconId::Eye: return "eye";
    case IconId::EyeOff: return "eye-off";
    case IconId::Lock: return "lock";
    case IconId::Unlock: return "unlock";
    case IconId::Cut: return "cut";
    case IconId::Carve: return "carve";
    case IconId::Clip: return "clip";
    case IconId::ClipFront: return "clip-front";
    case IconId::ClipBack: return "clip-back";
    case IconId::ClipSplit: return "clip-split";
    case IconId::ClipCap: return "clip-cap";
    case IconId::Material: return "material";
    case IconId::Texture: return "texture";
    case IconId::Data: return "data";
    case IconId::Model: return "model";
    case IconId::Document: return "document";
    case IconId::File: return "file";
    case IconId::ModeObject: return "mode-object";
    case IconId::ModeVertex: return "mode-vertex";
    case IconId::ModeEdge: return "mode-edge";
    case IconId::ModeFace: return "mode-face";
    case IconId::WindowMinimize: return "window-minimize";
    case IconId::WindowMaximize: return "window-maximize";
    case IconId::WindowRestore: return "window-restore";
    case IconId::WindowClose: return "window-close";
    case IconId::None:
    case IconId::Count:
        break;
    }
    return {};
}

IconId IconByName(std::string_view name)
{
    for (int id = 1; id < static_cast<int>(IconId::Count); ++id)
        if (!name.empty() && IconName(static_cast<IconId>(id)) == name)
            return static_cast<IconId>(id);
    return IconId::None;
}
