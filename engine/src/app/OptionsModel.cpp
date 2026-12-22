#include <app/OptionsModel.h>

#include <core/console/ConsoleRegistry.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>
#include <span>
#include <utility>

namespace
{
    // A row's control goes to the document by the name the catalog's file gives it.
    static_assert(FindEnumValue(OptionControl::Range)->Name == UiRowControls::Range);
    static_assert(FindEnumValue(OptionControl::Choice)->Name == UiRowControls::Choice);
    static_assert(FindEnumValue(OptionControl::Toggle)->Name == UiRowControls::Toggle);

    bool ControlSuits(const OptionRow& row, CVarType type)
    {
        switch (row.Control)
        {
        case OptionControl::Range:  return (type == CVarType::Int || type == CVarType::Double) && row.HasSteps();
        case OptionControl::Choice: return true;
        case OptionControl::Toggle: return type == CVarType::Bool;
        }
        return false;
    }

    std::span<const OptionChoice> ChoicesOf(const OptionRow& row)
    {
        static const std::vector<OptionChoice> kOffAndOn = { { "Off", "false" }, { "On", "true" } };
        return row.Control == OptionControl::Toggle ? kOffAndOn : row.Choices;
    }

    const OptionChoice* CurrentChoice(const OptionRow& row, const CVarMetadata& cvar)
    {
        const std::span<const OptionChoice> choices = ChoicesOf(row);
        const auto current = std::ranges::find_if(choices, [&](const OptionChoice& choice) {
            return ParseCVarValue(cvar.Type, choice.Value) == cvar.CurrentValue;
        });
        return current != choices.end() ? &*current : nullptr;
    }

    // A slider counts steps from its left end. RmlUi's starts at 0, and one given a higher
    // minimum reports that minimum as the player's choice before it is given a value.
    double StepCount(const OptionRow& row) { return std::round((row.Max - row.Min) / row.Step); }

    double NearestStep(const OptionRow& row, const CVarMetadata& cvar)
    {
        const auto* whole = std::get_if<std::int64_t>(&cvar.CurrentValue);
        const double value = whole != nullptr ? static_cast<double>(*whole) : std::get<double>(cvar.CurrentValue);
        return std::clamp(std::round((value - row.Min) / row.Step), 0.0, StepCount(row));
    }

    double ValueAtStep(const OptionRow& row, double step)
    {
        return step < StepCount(row) ? row.Min + step * row.Step : row.Max;
    }

    void PresentSlider(UiRow& shown, const OptionRow& row, const CVarMetadata& cvar)
    {
        shown.Min = 0.0;
        shown.Max = StepCount(row);
        shown.Step = 1.0;
        shown.Number = NearestStep(row, cvar);
        shown.Value = ToString(CVarValue{ ValueAtStep(row, shown.Number) });
    }

    void PresentChoices(UiRow& shown, const OptionRow& row, const CVarMetadata& cvar)
    {
        for (const OptionChoice& choice : ChoicesOf(row))
            shown.Choices.push_back(choice.Label);

        if (const OptionChoice* current = CurrentChoice(row, cvar))
        {
            shown.Value = current->Label;
            return;
        }
        // A drop-down shown a value it does not list picks its first entry and reports that as
        // the player's choice, so a value with no label is listed as itself.
        shown.Value = ToString(cvar.CurrentValue);
        shown.Choices.push_back(shown.Value);
    }

    UiRow PresentRow(const OptionRow& row, std::string_view section, const CVarMetadata& cvar)
    {
        UiRow shown;
        shown.Key = row.CVar;
        shown.Group = section;
        shown.Label = row.Label;
        if (!ControlSuits(row, cvar.Type))
            return shown;

        shown.Editable = true;
        shown.Control = FindEnumValue(row.Control)->Name;
        if (row.Control == OptionControl::Range)
            PresentSlider(shown, row, cvar);
        else
            PresentChoices(shown, row, cvar);
        return shown;
    }

    // A row's document holds every control and hides all but one, and the hidden ones report
    // changes too. A value of another control's kind is one of theirs.
    std::optional<CVarValue> ValueAskedBySlider(const OptionRow& row, const CVarMetadata& cvar, const UiValue& shown)
    {
        if (shown.Kind() != UiValueKind::Float && shown.Kind() != UiValueKind::Int)
            return std::nullopt;
        const double step = std::clamp(std::round(shown.AsFloat()), 0.0, StepCount(row));
        if (step == NearestStep(row, cvar))
            return std::nullopt;
        const double asked = ValueAtStep(row, step);
        if (cvar.Type == CVarType::Int)
            return CVarValue{ static_cast<std::int64_t>(std::llround(asked)) };
        return CVarValue{ asked };
    }

    std::optional<CVarValue> ValueAskedByChoice(const OptionRow& row, const CVarMetadata& cvar, const UiValue& shown)
    {
        if (shown.Kind() != UiValueKind::String)
            return std::nullopt;
        const std::span<const OptionChoice> choices = ChoicesOf(row);
        const auto asked = std::ranges::find(choices, shown.AsString(), &OptionChoice::Label);
        if (asked == choices.end() || &*asked == CurrentChoice(row, cvar))
            return std::nullopt;
        return ParseCVarValue(cvar.Type, asked->Value);
    }

    std::optional<CVarValue> ValueAsked(const OptionRow& row, const CVarMetadata& cvar, const UiValue& shown)
    {
        if (!ControlSuits(row, cvar.Type))
            return std::nullopt;
        return row.Control == OptionControl::Range ? ValueAskedBySlider(row, cvar, shown)
                                                   : ValueAskedByChoice(row, cvar, shown);
    }
}

void OptionsModel::RegisterRows(std::string_view owner, std::string_view section, std::vector<OptionRow> rows,
                                std::string_view afterCVar)
{
    for (OptionRow& row : rows)
        row.CVar = CanonicalConsoleName(row.CVar);
    auto entry = std::ranges::find_if(Registered, [&](const RegisteredRows& existing) {
        return existing.Owner == owner && existing.Section == section;
    });
    if (entry == Registered.end())
        entry = Registered.emplace(entry);
    *entry = { std::string(owner), std::string(section), CanonicalConsoleName(afterCVar), std::move(rows) };
}

void OptionsModel::UnregisterOwner(std::string_view owner)
{
    std::erase_if(Registered, [&](const RegisteredRows& entry) { return entry.Owner == owner; });
}

std::vector<OptionsModel::OfferedSection> OptionsModel::Offered(const ConsoleRegistry& registry) const
{
    std::vector<OfferedSection> sections;
    for (const OptionSection& authored : Catalog.Sections)
    {
        OfferedSection& section = sections.emplace_back(authored.Key, authored.Label);
        for (const OptionRow& row : authored.Rows)
            section.Rows.push_back(&row);
    }

    const auto isListed = [&](std::string_view cvar) {
        return std::ranges::any_of(sections, [&](const OfferedSection& section) {
            return std::ranges::find(section.Rows, cvar, &OptionRow::CVar) != section.Rows.end();
        });
    };
    for (const RegisteredRows& added : Registered)
    {
        auto section = std::ranges::find(sections, added.Section, &OfferedSection::Key);
        if (section == sections.end())
            section = sections.emplace(section, added.Section, added.Section);

        const auto anchor = std::ranges::find(section->Rows, added.AfterCVar, &OptionRow::CVar);
        auto position = anchor != section->Rows.end() ? std::next(anchor) : section->Rows.end();
        for (const OptionRow& row : added.Rows)
        {
            if (!isListed(row.CVar))
                position = std::next(section->Rows.insert(position, &row));
        }
    }

    for (OfferedSection& section : sections)
        std::erase_if(section.Rows, [&](const OptionRow* row) { return registry.FindCVar(row->CVar) == nullptr; });
    std::erase_if(sections, [](const OfferedSection& section) { return section.Rows.empty(); });
    return sections;
}

bool OptionsModel::OffersAny(const ConsoleRegistry& registry) const
{
    const auto anyOffered = [&](const auto& group) {
        return std::ranges::any_of(group.Rows,
                                   [&](const OptionRow& row) { return registry.FindCVar(row.CVar) != nullptr; });
    };
    return std::ranges::any_of(Catalog.Sections, anyOffered) || std::ranges::any_of(Registered, anyOffered);
}

PresentedOptions OptionsModel::Present(const ConsoleRegistry& registry) const
{
    PresentedOptions shown;
    for (const OfferedSection& section : Offered(registry))
    {
        UiRow& heading = shown.Sections.emplace_back();
        heading.Key = section.Key;
        heading.Label = section.Label;
        for (const OptionRow* row : section.Rows)
            shown.Rows.push_back(PresentRow(*row, section.Key, *registry.FindCVar(row->CVar)));
    }
    return shown;
}

bool OptionsModel::Apply(ConsoleRegistry& registry, std::string_view cvar, const UiValue& shown) const
{
    for (const OfferedSection& section : Offered(registry))
    {
        const auto row = std::ranges::find(section.Rows, cvar, &OptionRow::CVar);
        if (row == section.Rows.end())
            continue;
        const std::optional<CVarValue> asked = ValueAsked(**row, *registry.FindCVar(cvar), shown);
        return asked.has_value()
            && registry.SetCVar(cvar, *asked, { "options" }, ConsolePhase::EngineReady).Succeeded();
    }
    return false;
}
