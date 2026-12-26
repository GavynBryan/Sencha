#pragma once

#include "authoring/AnatomyRegions.h"
#include "properties/PropertySource.h"

#include <cstddef>
#include <string>
#include <vector>

struct AnatomyAuthoring;

// What a hit on the picked shape counts as.
class AnatomyHitProperties final : public CommitOnlyPropertySource
{
public:
    explicit AnatomyHitProperties(AnatomyAuthoring& body) : Body(body) {}

    [[nodiscard]] std::vector<PropertyNode> Nodes() const override;
    PropertyEditResult CommitEdit(std::string_view key, std::string_view value) override;

private:
    [[nodiscard]] const std::string& Region(std::size_t part) const;
    [[nodiscard]] std::vector<RegionChoice> Regions(std::size_t part) const;

    AnatomyAuthoring& Body;
};
