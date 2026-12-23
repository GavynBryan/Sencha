#pragma once

#include <string>
#include <string_view>

class ConsoleRegistry;
class DebugLineList;
class World;

struct DebugLineDrawingDesc
{
    std::string_view CVar;
    std::string_view Channel;
    std::string_view Owner;
    std::string_view Help;
};

// What one producer draws in a DebugLineChannels channel of its own while a cvar, off by default, asks for it.
class DebugLineDrawing
{
public:
    // Registers the cvar. Without a console nothing is ever drawn.
    DebugLineDrawing(ConsoleRegistry* console, const DebugLineDrawingDesc& desc);

    [[nodiscard]] bool Asked() const;
    // Whether the last Begin gave lines, which stay in the channel until one does not.
    [[nodiscard]] bool Drawn() const { return HasDrawn; }

    // The channel, emptied, to draw into. Null when not asked, having emptied what was drawn before.
    [[nodiscard]] DebugLineList* Begin(World& world);

private:
    ConsoleRegistry* Console;
    std::string CVar;
    std::string Channel;
    bool HasDrawn = false;
};
