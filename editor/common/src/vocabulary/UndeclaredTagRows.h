#pragma once

#include "properties/PropertySource.h"

#include <functional>
#include <string>
#include <string_view>
#include <vector>

class TagDeclarations;

// The gameplay tags something names and the project declares nowhere, a row each with the verb that declares it.
class UndeclaredTagRows final : public ReadOnlyPropertySource
{
public:
    static constexpr std::string_view kHeading = "Undeclared tags";

    // `names` answers which, `refused` hears why one could not be declared, or empty once one was.
    UndeclaredTagRows(TagDeclarations& declarations, std::function<std::vector<std::string>()> names,
                      std::function<void(std::string)> refused);

    [[nodiscard]] std::vector<PropertyNode> Nodes() const override;
    PropertyEditResult Act(std::string_view key, std::string_view verb, std::string_view choice) override;

private:
    TagDeclarations& Declarations;
    std::function<std::vector<std::string>()> Names;
    std::function<void(std::string)> Refused;
};
