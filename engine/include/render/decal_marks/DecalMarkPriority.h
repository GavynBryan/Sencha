#pragma once

#include <cstdint>

// Which marks give way where there is not room for all. docs/renderer/decals.md, "Which gives way".
enum class DecalMarkPriority : std::uint8_t
{
    Wanted,   // what content asked for, such as a weapon's hole
    Optional, // makes room for any other mark, and takes room only from its own kind
};
