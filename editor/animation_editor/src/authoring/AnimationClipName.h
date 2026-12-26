#pragma once

#include "text/PathLeaf.h"

#include <string_view>

// "Walk" of both "asset://hero/Walk.sanim" and "asset://hero.glb#anim:Walk", as a clip cooked from a mesh is named.
[[nodiscard]] constexpr std::string_view AnimationClipName(std::string_view clipPath)
{
    constexpr std::string_view kFromMesh = "#anim:";
    if (const std::size_t from = clipPath.rfind(kFromMesh); from != std::string_view::npos)
        return clipPath.substr(from + kFromMesh.size());
    const std::string_view leaf = PathLeaf(clipPath);
    return leaf.substr(0, leaf.find('.'));
}
