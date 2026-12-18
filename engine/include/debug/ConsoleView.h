#pragma once

#include <core/console/ConsoleHistory.h>
#include <debug/ConsoleFeed.h>

#include <array>
#include <string>
#include <vector>

class ConsoleService;
class LogHistory;
class Logger;

// What the console body keeps between frames. Holds no ImGui handles.
struct ConsoleViewState
{
    std::array<bool, 5> LevelFilter{ true, true, true, true, true };
    char CategoryFilter[128] = {};
    ConsoleFeed Feed;
    bool ScrollToBottom = true;

    char Input[256] = {};
    ConsoleHistory History;
    std::vector<std::string> Suggestions;
    int SelectedSuggestion = -1;
    bool RefocusInput = false;
    bool Initialized = false; // history capacity read from cvar on first draw
};

// Draws the console body: toolbar, output, autosuggest list and input box. The
// caller owns the surrounding window and the state. What is typed and answered
// goes to `transcript`, and the feed shows it back from the history.
void DrawConsoleView(const LogHistory& history, ConsoleService& console, const Logger& transcript,
                     ConsoleViewState& state);
