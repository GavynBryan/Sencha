#pragma once

#include <app/PauseMenu.h>
#include <ui/UiScreenDesc.h>

#include <functional>
#include <string>
#include <string_view>

class ConsoleRegistry;
class OptionsModel;
class UiService;

// What an options document is given and what it may ask for: the lists `sections` and `rows`,
// the section shown, `active_section`, and the action `options_set(key, value)`.
// Docs: docs/gameplay/options.md.
[[nodiscard]] UiScreenDesc DescribeOptionsScreen(std::string package, std::string_view openAt = {});

struct OptionsPageParts
{
    UiService& Ui;
    const OptionsModel& Options;
    ConsoleRegistry& Registry;
    std::function<void()> SaveSettings;
};

// The options screen as a page for PauseMenu::Push. Saves as it closes. What `parts` refers to
// has to outlive the page.
[[nodiscard]] PauseMenu::Page MakeOptionsPage(OptionsPageParts parts, std::string package,
                                              std::string_view openAt = {});
