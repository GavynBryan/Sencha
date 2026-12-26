#pragma once

#include "properties/PropertySource.h"

#include <cstddef>

struct AnatomyAuthoring;

// The picked part's shapes: which of them is picked, making more or fewer, and its numbers folded beneath.
class AnatomyShapeProperties final : public IPropertySource
{
public:
    explicit AnatomyShapeProperties(AnatomyAuthoring& body) : Body(body) {}

    [[nodiscard]] std::vector<PropertyNode> Nodes() const override;
    bool BeginEdit(std::string_view key) override;
    PropertyEditResult PreviewEdit(std::string_view key, std::string_view value) override;
    PropertyEditResult CommitEdit(std::string_view key, std::string_view value) override;
    void CancelEdit(std::string_view key) override;
    PropertyEditResult Act(std::string_view key, std::string_view verb, std::string_view choice) override;

private:
    [[nodiscard]] PropertyNode Splitting(std::size_t part) const;

    AnatomyAuthoring& Body;
};
