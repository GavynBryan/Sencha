#pragma once

#include <authored/AuthoredQueryCall.h>
#include <authored/AuthoredQueryRegistry.h>
#include <logic/selection/SelectionTableDesc.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class GameplayTagRegistry;

// One query with its arguments. A table asks each once a run, however many considerations read it.
struct SelectionQuestion
{
    std::string Query;
    AuthoredQueryCall Call;
    // Argument slots the table's entities fill, beside the entity each takes.
    std::vector<std::size_t> EntitySlots;
    std::vector<std::uint8_t> Entities;
};

struct SelectionConsideration
{
    // Which of the table's questions it reads.
    std::uint32_t Question = 0;
    ConsiderationRule Rule;
};

struct SelectionOption
{
    std::string Name;
    float CommitSeconds = 0.0f;
    std::vector<SelectionConsideration> Considerations;
};

// A table bound into one World: its queries resolved, and the tags they are asked about.
class SelectionTable
{
public:
    [[nodiscard]] std::string_view Name() const { return Name_; }
    [[nodiscard]] std::span<const std::string> Entities() const { return Entities_; }
    [[nodiscard]] std::span<const SelectionQuestion> Questions() const { return Questions_; }
    [[nodiscard]] std::span<const SelectionOption> Options() const { return Options_; }

private:
    friend bool BindSelectionTable(const SelectionTableDesc&, const AuthoredQueryRegistry*,
                                   const GameplayTagRegistry*, SelectionTable&, std::vector<std::string>&);

    std::string Name_;
    std::vector<std::string> Entities_;
    std::vector<SelectionQuestion> Questions_;
    std::vector<SelectionOption> Options_;
};

// Owner thread. Collects every problem before returning false.
[[nodiscard]] bool BindSelectionTable(const SelectionTableDesc& desc,
                                      const AuthoredQueryRegistry* queries,
                                      const GameplayTagRegistry* tags,
                                      SelectionTable& out,
                                      std::vector<std::string>& errors);
