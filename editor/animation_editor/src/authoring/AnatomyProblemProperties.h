#pragma once

#include "properties/PropertySource.h"

struct AnatomyAuthoring;

// Everything wrong with a body: why the game would use none of it, then each part's problem by the part's name, a limb and
// the one across from it as one where the same is wrong with both.
class AnatomyProblemProperties final : public ReadOnlyPropertySource
{
public:
    explicit AnatomyProblemProperties(AnatomyAuthoring& body) : Body(body) {}

    [[nodiscard]] std::vector<PropertyNode> Nodes() const override;
    PropertyEditResult Act(std::string_view key, std::string_view verb, std::string_view choice) override;

private:
    void AppendRefusal(std::vector<PropertyNode>& nodes) const;
    void AppendLoose(std::vector<PropertyNode>& nodes) const;

    AnatomyAuthoring& Body;
};
