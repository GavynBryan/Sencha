#pragma once

#include "authoring/AnatomyReading.h"
#include "properties/PropertySource.h"

#include <string>

struct AnatomyAuthoring;

// The Body lens's card for the whole body: how many parts are only guesses, how finely the guess divides it, its
// weight, and what is wrong on any part.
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
    AnatomyAuthoring& Body;
    // As the slider's drag began: every step of it divides that, not what the last step left.
    AnatomyReading Divided;
};
