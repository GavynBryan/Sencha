#pragma once

#include <authored/AuthoredAnnotations.h>
#include <core/metadata/EnumSchema.h>

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// The settings a player is offered: which cvar each changes, what it is called, the
// control that changes it, and the section it sits in. Docs: docs/gameplay/options.md.

inline constexpr std::string_view kOptionsCatalogType = "options.catalog";
inline constexpr std::string_view kOptionsCatalogAsset = "asset://data/options.sdata";

enum class OptionControl : std::uint8_t
{
    Range,
    Choice,
    Toggle,
};

template<>
struct EnumSchema<OptionControl>
{
    static constexpr std::array Values = {
        EnumValue{ OptionControl::Range, "range", "Slider", "A number between two bounds." },
        EnumValue{ OptionControl::Choice, "choice", "Choice", "One of a fixed list." },
        EnumValue{ OptionControl::Toggle, "toggle", "Toggle", "Off or On, for a yes-or-no setting." },
    };
};

struct SENCHA_RECORD OptionChoice
{
    SENCHA_FIELD("label") SENCHA_LABEL("Label") SENCHA_TOOLTIP("What the player reads.")
    std::string Label{};

    SENCHA_FIELD("value") SENCHA_LABEL("Value") SENCHA_TOOLTIP("What the setting becomes, as typed in the console.")
    std::string Value{};
};

struct SENCHA_RECORD OptionRow
{
    SENCHA_FIELD("label") SENCHA_LABEL("Label") SENCHA_TOOLTIP("What the player reads.")
    std::string Label{};

    SENCHA_FIELD("cvar") SENCHA_LABEL("Setting")
    SENCHA_TOOLTIP("The console variable it changes. The row is offered only while there is one.")
    std::string CVar{};

    SENCHA_FIELD("control") SENCHA_LABEL("Control")
    OptionControl Control = OptionControl::Range;

    SENCHA_FIELD("min") SENCHA_LABEL("Least") SENCHA_TOOLTIP("The left end of a slider.") SENCHA_OPTIONAL
    double Min = 0.0;

    SENCHA_FIELD("max") SENCHA_LABEL("Most") SENCHA_TOOLTIP("The right end of a slider.") SENCHA_OPTIONAL
    double Max = 1.0;

    SENCHA_FIELD("step") SENCHA_LABEL("Step") SENCHA_TOOLTIP("How far one nudge moves a slider.") SENCHA_OPTIONAL
    double Step = 0.05;

    SENCHA_FIELD("choices") SENCHA_LABEL("Choices") SENCHA_TOOLTIP("What a choice offers, in order.") SENCHA_OPTIONAL
    std::vector<OptionChoice> Choices{};

    [[nodiscard]] bool HasSteps() const { return Step > 0.0 && Max - Min >= Step / 2.0; }

    // Refuses a row with no label or setting, a slider with nowhere to go, and a choice of nothing.
    static std::string Finish(OptionRow& row);
};

struct SENCHA_RECORD OptionSection
{
    SENCHA_FIELD("key") SENCHA_LABEL("Key") SENCHA_TOOLTIP("The name code and documents know it by.")
    std::string Key{};

    SENCHA_FIELD("label") SENCHA_LABEL("Label") SENCHA_TOOLTIP("What the player reads, on a tab or a heading.")
    std::string Label{};

    SENCHA_FIELD("rows") SENCHA_LABEL("Rows") SENCHA_OPTIONAL
    std::vector<OptionRow> Rows{};
};

struct SENCHA_DATA_TYPE("options.catalog", 1)
       SENCHA_LABEL("Options")
       SENCHA_DESCRIPTION("The settings the options menu offers a player, in sections.")
OptionsCatalog
{
    SENCHA_FIELD("sections") SENCHA_LABEL("Sections")
    std::vector<OptionSection> Sections{};

    // Refuses a section with no key or label, two with one key, and a setting offered twice.
    static std::string Finish(OptionsCatalog& catalog);
};

#if !defined(SENCHA_CODEGEN)
#  include <core/console/OptionsCatalog.sencha.h>
#endif
