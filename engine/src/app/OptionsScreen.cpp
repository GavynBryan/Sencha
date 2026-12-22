#include <app/OptionsScreen.h>

#include <app/OptionsModel.h>
#include <ui/UiAction.h>
#include <ui/UiService.h>

#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

namespace
{
    // Positions in the lists DescribeOptionsScreen declares.
    const UiModelPropertyId kActiveSection = UiPropertyIdAt(2);
    const UiModelRowsId kSections = UiRowsIdAt(0);
    const UiModelRowsId kRows = UiRowsIdAt(1);

    // Fills in the rows, or empties them for a frame when they are not the ones shown. The
    // document reuses its elements by position, and a slider handed another row's bounds
    // reports a change. True when they are still to be filled in.
    bool EmptyOrFillRows(UiService& ui, UiScreenHandle screen, const std::vector<UiRow>& rows)
    {
        const std::vector<UiRow> shown = ui.GetRows(screen, kRows);
        const bool reusable = shown.empty() || std::ranges::equal(shown, rows, {}, &UiRow::Key, &UiRow::Key);
        (void)ui.SetRows(screen, kRows, reusable ? rows : std::vector<UiRow>{});
        return !reusable;
    }

    // A section can go while it is shown, when the game that registered it does.
    void ForgetActiveSectionIfGone(UiService& ui, UiScreenHandle screen, const std::vector<UiRow>& sections)
    {
        const UiValue active = ui.GetValue(screen, kActiveSection);
        if (std::ranges::find(sections, active.AsString(), &UiRow::Key) == sections.end())
            (void)ui.SetValue(screen, kActiveSection, UiValue(std::string{}));
    }
}

UiScreenDesc DescribeOptionsScreen(std::string package, std::string_view openAt)
{
    UiScreenDesc desc;
    desc.PackagePath = std::move(package);
    desc.ModelName = "options";
    desc.Modal = true;
    desc.Properties = {
        UiModelProperty{ "title", UiValue(std::string("Options")) },
        UiModelProperty{ "hint", UiValue(std::string("Select a setting to change it.")) },
        // The document's to write. Empty until it picks one, and what empty looks like is its choice.
        UiModelProperty{ .Path = "active_section", .Initial = UiValue(std::string(openAt)), .Editable = true },
    };
    desc.RowLists = { "sections", "rows" };
    desc.Actions = { "options_set" };
    return desc;
}

PauseMenu::Page MakeOptionsPage(OptionsPageParts parts, std::string package, std::string_view openAt)
{
    PauseMenu::Page page;
    page.Desc = DescribeOptionsScreen(std::move(package), openAt);
    const auto emptied = std::make_shared<bool>(false);
    page.IsStale = [emptied] { return *emptied; };
    page.Publish = [emptied, &ui = parts.Ui, &options = parts.Options,
                    &registry = parts.Registry](UiScreenHandle screen) {
        const PresentedOptions shown = options.Present(registry);
        (void)ui.SetRows(screen, kSections, shown.Sections);
        *emptied = EmptyOrFillRows(ui, screen, shown.Rows);
        ForgetActiveSectionIfGone(ui, screen, shown.Sections);
    };
    page.OnAction = [&options = parts.Options, &registry = parts.Registry](const UiAction& action) {
        (void)options.Apply(registry, action.Arg(0).AsString(), action.Arg(1));
    };
    page.Closed = std::move(parts.SaveSettings);
    return page;
}
