#pragma once

#include <core/json/JsonValue.h>
#include <core/metadata/DataSchema.h>
#include <gameplay_tags/GameplayTagQueryNames.h>
#include <math/ConsiderationRule.h>

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// A table compiled with no World, shared by every World that binds it.
// Authored form: docs/gameplay/selection.md.

inline constexpr std::string_view kSelectionTableTypeName = "selection.table";
inline constexpr std::uint32_t kMaxSelectionOptions = 64;
inline constexpr std::uint32_t kMaxSelectionConsiderations = 32;

enum class SelectionMode : std::uint8_t
{
    Best,
    PickFromBand,
    // The first that qualifies, in authored order, whatever the scores.
    First,
};

// A query argument that takes one of the table's entities rather than a constant.
struct SelectionEntityArgument
{
    std::string Argument;
    std::uint8_t Entity = 0;

    bool operator==(const SelectionEntityArgument&) const = default;
};

struct SelectionConsiderationDesc
{
    // An authored query whose numeric answer is the value.
    std::string Query;
    // The querier takes the query's asker argument when nothing here does.
    std::vector<SelectionEntityArgument> EntityArguments;
    JsonValue Constants;

    ConsiderationRule Rule;

    bool operator==(const SelectionConsiderationDesc& other) const;
};

struct SelectionOptionDesc
{
    std::string Name;
    // Once chosen, the option is kept this long unless the table is interrupted.
    float CommitSeconds = 0.0f;
    std::vector<SelectionConsiderationDesc> Considerations;
};

struct SelectionTableDesc
{
    std::string Name;
    // Index 0 is the querier; authored entities follow in authored order.
    std::vector<std::string> Entities;
    std::vector<SelectionOptionDesc> Options;
    // Another option replaces the current one only when it scores this much more.
    float SwitchMargin = 0.0f;
    SelectionMode Mode = SelectionMode::Best;
    float BandWidth = 0.0f;
    // Tags on the querier that end a commitment early.
    GameplayTagQueryNames Interrupt;
};

// Reads one consideration that MakeSelectionConsiderationField's schema accepted. It may
// ask about `entities` by name; index 0 is the querier.
[[nodiscard]] bool CompileSelectionConsideration(const JsonValue& step, std::span<const std::string> entities,
                                                 SelectionConsiderationDesc& out, std::string_view subject,
                                                 std::vector<std::string>& errors);
[[nodiscard]] DataFieldSchema MakeSelectionConsiderationField();

// Collects every problem before returning false.
[[nodiscard]] bool CompileSelectionTableDesc(const JsonValue& data, SelectionTableDesc& out,
                                             std::vector<std::string>& errors);

[[nodiscard]] DataSchema MakeSelectionTableSchema();
