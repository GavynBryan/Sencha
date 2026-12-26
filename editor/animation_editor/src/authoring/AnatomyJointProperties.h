#pragma once

#include "properties/PropertySource.h"

#include <cstddef>
#include <string>

struct AnatomyAuthoring;

// The picked part's joint: what it hangs from, how it bends, and its angles folded beneath.
class AnatomyJointProperties final : public IPropertySource
{
public:
    explicit AnatomyJointProperties(AnatomyAuthoring& body) : Body(body) {}

    [[nodiscard]] std::vector<PropertyNode> Nodes() const override;
    bool BeginEdit(std::string_view key) override;
    PropertyEditResult PreviewEdit(std::string_view key, std::string_view value) override;
    PropertyEditResult CommitEdit(std::string_view key, std::string_view value) override;
    void CancelEdit(std::string_view key) override;

private:
    [[nodiscard]] PropertyNode Holder(std::size_t part) const;
    [[nodiscard]] PropertyEditResult HangFrom(std::size_t part, std::string_view name);
    [[nodiscard]] PropertyEditResult BendAs(std::size_t part, std::string_view kind);

    AnatomyAuthoring& Body;
};
