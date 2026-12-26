#pragma once

#include <core/json/JsonValue.h>
#include <core/metadata/DataSchema.h>
#include <math/ConsiderationRule.h>

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// A table made with no World, for BindSelectionTable to bind into one.
// Docs: docs/gameplay/selection.md.

// As many as SelectionRunInput::Unavailable can rule out. Options after them can be asked about, not ruled out.
inline constexpr std::uint32_t kMaxSelectionOptions = 64;

// What `option` is in SelectionRunInput::Unavailable.
[[nodiscard]] constexpr std::uint64_t SelectionOptionBit(std::uint32_t option)
{
    return option < kMaxSelectionOptions ? std::uint64_t{ 1 } << option : 0;
}
inline constexpr std::uint32_t kMaxSelectionConsiderations = 32;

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
    // Once chosen, the option is kept this long while it qualifies.
    float CommitSeconds = 0.0f;
    std::vector<SelectionConsiderationDesc> Considerations;
};

struct SelectionTableDesc
{
    std::string Name;
    // Index 0 is the querier.
    std::vector<std::string> Entities;
    std::vector<SelectionOptionDesc> Options;
};

// Reads one consideration that MakeSelectionConsiderationField's schema accepted. It may
// ask about `entities` by name; index 0 is the querier.
[[nodiscard]] bool CompileSelectionConsideration(const JsonValue& step, std::span<const std::string> entities,
                                                 SelectionConsiderationDesc& out, std::string_view subject,
                                                 std::vector<std::string>& errors);
[[nodiscard]] DataFieldSchema MakeSelectionConsiderationField();
