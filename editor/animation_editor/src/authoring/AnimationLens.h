#pragma once

#include <cstdint>
#include <string_view>

// What the card, the drawer and the deck's lanes are about when nothing more
// particular is picked (docs/editor/animation-workspace.md, Lenses).
enum class AnimationLens : std::uint8_t
{
    Rules,
    Layers,
    Flow,
    Blends,
    RootMotion,
    Facts,
    Requests,
    Events,
    Body,
};

// The action that closes the document the card is about.
inline constexpr std::string_view kCloseAnimationDocument = "animation.document.close";
