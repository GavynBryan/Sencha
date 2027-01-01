#pragma once

#include "authoring/AbilityOpContract.h"
#include "properties/PropertySource.h"

#include <core/json/JsonValue.h>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class AbilityWorkbench;

// What the selected op is given, laid out from its contract: each a source and a
// value, set as one step of the ability's journal.
class AbilityArgumentProperties final : public CommitOnlyPropertySource
{
public:
    // `createEffect` makes a new effect for the argument named, when one asks for one.
    AbilityArgumentProperties(AbilityWorkbench& workbench, std::function<void(std::string argument)> createEffect);

    [[nodiscard]] std::vector<PropertyNode> Nodes() const override;
    PropertyEditResult CommitEdit(std::string_view key, std::string_view value) override;
    [[nodiscard]] std::vector<std::string> Candidates(std::string_view key) const override;
    PropertyEditResult Act(std::string_view key, std::string_view verb, std::string_view choice) override;

private:
    // The selected op, and what it may be given.
    struct SelectedOp
    {
        std::string Path;
        const JsonValue& Op;
        AbilityOpContract Contract;
    };
    [[nodiscard]] std::optional<SelectedOp> Selected() const;

    AbilityWorkbench& Workbench;
    std::function<void(std::string)> CreateEffect;
};
