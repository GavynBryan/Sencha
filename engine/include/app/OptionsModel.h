#pragma once

#include <core/console/OptionsCatalog.h>
#include <ui/UiScreenDesc.h>
#include <ui/UiValue.h>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

class ConsoleRegistry;

struct PresentedOptions
{
    std::vector<UiRow> Sections; // Key and Label.
    std::vector<UiRow> Rows;     // Of every section: Key is the row's cvar, Group its section's key.
};

// The options menu's settings, read from cvars and written back to them. A row is offered while
// its cvar is registered, and a section while it has such a row. How they are laid out is the
// document's. Docs: docs/gameplay/options.md.
class OptionsModel
{
public:
    void SetCatalog(OptionsCatalog catalog) { Catalog = std::move(catalog); }

    // Adds rows to a section, after the row for `afterCVar` or else last. An unknown section is
    // added at the end, with its key for a label. A setting that already has a row keeps that one.
    // Registering the same owner and section again replaces the rows.
    void RegisterRows(std::string_view owner, std::string_view section, std::vector<OptionRow> rows,
                      std::string_view afterCVar = {});
    void UnregisterOwner(std::string_view owner);

    [[nodiscard]] bool OffersAny(const ConsoleRegistry& registry) const;

    [[nodiscard]] PresentedOptions Present(const ConsoleRegistry& registry) const;

    // Writes what a row's control now shows: steps from the left for a slider, a label for the
    // others. False when nothing changed: the setting was that already, or the value is not one
    // this row's control reports.
    bool Apply(ConsoleRegistry& registry, std::string_view cvar, const UiValue& shown) const;

private:
    struct RegisteredRows
    {
        std::string Owner;
        std::string Section;
        std::string AfterCVar;
        std::vector<OptionRow> Rows;
    };

    // A section as offered now. Points into Catalog and Registered.
    struct OfferedSection
    {
        std::string_view Key;
        std::string_view Label;
        std::vector<const OptionRow*> Rows;
    };

    [[nodiscard]] std::vector<OfferedSection> Offered(const ConsoleRegistry& registry) const;

    OptionsCatalog Catalog;
    std::vector<RegisteredRows> Registered;
};
