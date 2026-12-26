#pragma once

#include "properties/PropertySource.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

struct AnatomyAuthoring;

// The picked part itself: its name, what is wrong with it, whether it is still the guess's, and its bone.
class AnatomyPartProperties final : public IPropertySource
{
public:
    explicit AnatomyPartProperties(AnatomyAuthoring& body) : Body(body) {}

    [[nodiscard]] std::string Title() const;
    // Moves on with the part and the shape picked.
    [[nodiscard]] std::uint64_t Revision() const;

    [[nodiscard]] std::vector<PropertyNode> Nodes() const override;
    bool BeginEdit(std::string_view key) override;
    PropertyEditResult PreviewEdit(std::string_view key, std::string_view value) override;
    PropertyEditResult CommitEdit(std::string_view key, std::string_view value) override;
    void CancelEdit(std::string_view) override {}
    PropertyEditResult Act(std::string_view key, std::string_view verb, std::string_view choice) override;

private:
    void AppendProblem(std::size_t part, std::vector<PropertyNode>& nodes) const;
    [[nodiscard]] PropertyEditResult Rename(std::size_t part, std::string_view name);

    AnatomyAuthoring& Body;
};

inline constexpr std::string_view kAnatomyPartName = "name";
