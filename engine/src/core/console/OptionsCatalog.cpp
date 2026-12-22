#include <core/console/OptionsCatalog.h>

#include <core/console/ConsoleRegistry.h>

#include <algorithm>
#include <format>
#include <set>
#include <string_view>

static_assert(DataTypeDefinition<OptionsCatalog>::TypeName == kOptionsCatalogType);

std::string OptionRow::Finish(OptionRow& row)
{
    row.CVar = CanonicalConsoleName(row.CVar);
    if (row.Label.empty())
        return std::format("the row for '{}' has no label", row.CVar);
    if (row.CVar.empty())
        return std::format("the row '{}' names no cvar", row.Label);
    if (row.Control == OptionControl::Range && !row.HasSteps())
        return std::format("the slider '{}' needs a step above zero that fits between its min and max", row.Label);
    if (row.Control == OptionControl::Choice && row.Choices.empty())
        return std::format("the choice '{}' offers nothing", row.Label);
    for (const OptionChoice& choice : row.Choices)
    {
        if (std::ranges::count(row.Choices, choice.Label, &OptionChoice::Label) > 1)
            return std::format("the choice '{}' offers '{}' twice", row.Label, choice.Label);
    }
    return {};
}

std::string OptionsCatalog::Finish(OptionsCatalog& catalog)
{
    std::set<std::string_view> settings;
    for (const OptionSection& section : catalog.Sections)
    {
        if (section.Key.empty() || section.Label.empty())
            return "a section needs a key and a label";
        if (std::ranges::count(catalog.Sections, section.Key, &OptionSection::Key) > 1)
            return std::format("two sections have the key '{}'", section.Key);
        for (const OptionRow& row : section.Rows)
        {
            if (!settings.insert(row.CVar).second)
                return std::format("'{}' is offered twice", row.CVar);
        }
    }
    return {};
}
