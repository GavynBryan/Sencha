#pragma once

#include "authoring/PrefabDerivation.h"
#include "properties/PropertySource.h"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

// A data definition a prefab names, and whether a new prefab made from it has its own unless told otherwise.
struct NamedDefinition
{
    std::string AssetPath;
    AssetId Id;
    bool ComesAlong = false;
    // Abstract, so the game loads nothing that names it: a new prefab always has its own.
    bool OnlyBuiltOn = false;
};

// What to make: the scene, and each definition that comes along with it.
struct PrefabOrder
{
    PrefabDerivation How = PrefabDerivation::Variant;
    DerivedAsset Scene;
    std::vector<DerivedAsset> Along;
};

// A new prefab made from another, as properties: where it goes, whether it follows the original, and which of the
// original's definitions it gets its own of. Create hands the order to the creation it is given.
class PrefabCreation final : public CommitOnlyPropertySource
{
public:
    // Says why it could not in `error`.
    using CreateFn = std::function<bool(const PrefabOrder& order, std::string& error)>;

    explicit PrefabCreation(CreateFn create)
        : Create(std::move(create))
    {
    }

    // `over` is the open document (EditorDocument::Instance), which the new prefab takes the place of.
    void Begin(std::string original, AssetId originalId, std::vector<NamedDefinition> definitions, std::uint64_t over);
    void Cancel() { Original.clear(); }
    // From Begin until the prefab is made or given up.
    [[nodiscard]] bool IsAsking() const { return !Original.empty(); }
    [[nodiscard]] bool IsAskingOver(std::uint64_t document) const { return IsAsking() && Over == document; }

    [[nodiscard]] PrefabOrder Order() const;

    [[nodiscard]] std::vector<PropertyNode> Nodes() const override;
    PropertyEditResult CommitEdit(std::string_view key, std::string_view value) override;
    PropertyEditResult Act(std::string_view key, std::string_view verb, std::string_view choice) override;

private:
    CreateFn Create;
    std::string Original;
    std::uint64_t Over = 0;
    AssetId OriginalId;
    std::vector<NamedDefinition> Definitions;
    PrefabDerivation How = PrefabDerivation::Variant;
    // Relative to the content root, without its extension.
    std::string Path;
    std::string Problem;
};
