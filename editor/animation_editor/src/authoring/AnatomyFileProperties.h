#pragma once

#include "properties/PropertySource.h"

struct AnatomyAuthoring;

// Which file a body is in, what names it there, and what saving now writes.
class AnatomyFileProperties final : public ReadOnlyPropertySource
{
public:
    explicit AnatomyFileProperties(const AnatomyAuthoring& body) : Body(body) {}

    [[nodiscard]] std::vector<PropertyNode> Nodes() const override;

private:
    const AnatomyAuthoring& Body;
};
