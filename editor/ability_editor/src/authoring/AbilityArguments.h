#pragma once

#include "properties/PropertySource.h"

#include <core/json/JsonValue.h>
#include <core/metadata/DataSchema.h>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class AbilityWorkbench;
class VocabularyCatalog;

// The arguments the verb, lease or query `op` runs takes, as its catalog
// declares them; null for an op that runs none of them, or one nothing declares.
[[nodiscard]] const DataFieldSchema* AbilityOpContract(const JsonValue& op, const VocabularyCatalog& names);

// The selected op's arguments, laid out from its contract: each a source and a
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
        const DataFieldSchema& Contract;
        const JsonValue& Ability;
    };
    [[nodiscard]] std::optional<SelectedOp> Selected() const;

    AbilityWorkbench& Workbench;
    std::function<void(std::string)> CreateEffect;
};
