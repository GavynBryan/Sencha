#pragma once

#include "authoring/AnatomyReading.h"
#include "properties/PropertySource.h"

#include <string>

struct AnatomyAuthoring;

// The whole body: how many parts are only guesses, how finely the guess divides it, and its weight.
class AnatomyBodyProperties final : public IPropertySource
{
public:
    explicit AnatomyBodyProperties(AnatomyAuthoring& body) : Body(body) {}

    [[nodiscard]] std::string Title() const;
    [[nodiscard]] std::vector<PropertyNode> Nodes() const override;
    bool BeginEdit(std::string_view key) override;
    PropertyEditResult PreviewEdit(std::string_view key, std::string_view value) override;
    PropertyEditResult CommitEdit(std::string_view key, std::string_view value) override;
    void CancelEdit(std::string_view key) override;
    PropertyEditResult Act(std::string_view key, std::string_view verb, std::string_view choice) override;

private:
    void AppendSettings(std::vector<PropertyNode>& nodes) const;

    AnatomyAuthoring& Body;
    // As the slider's drag began: every step of it divides that, not what the last step left.
    AnatomyReading Divided;
};
