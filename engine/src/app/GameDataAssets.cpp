#include <app/GameDataAssets.h>

#include <app/Game.h>
#include <assets/runtime/RuntimeAssets.h>

#include <algorithm>

namespace
{
std::vector<std::string> Names(const DataAssetTypeRegistry& types)
{
    std::vector<std::string> names;
    for (const DataAssetTypeRegistration& entry : types.Entries())
        names.push_back(entry.Name);
    return names;
}

std::vector<std::string> Names(const DataSchemaRegistry& schemas)
{
    std::vector<std::string> names;
    for (const DataSchema& entry : schemas.Entries())
        names.push_back(entry.TypeName);
    return names;
}

std::vector<std::string> Added(const std::vector<std::string>& before, std::vector<std::string> after)
{
    std::erase_if(after, [&](const std::string& name) { return std::find(before.begin(), before.end(), name) != before.end(); });
    return after;
}
} // namespace

void RegisterGameDataAssets(Game& game, RuntimeAssets& assets)
{
    const std::vector<std::string> types = Names(assets.DataTypes);
    const std::vector<std::string> schemas = Names(assets.DataSchemas);
    game.OnRegisterDataAssetTypes(assets.DataTypes, assets.DataSchemas);
    assets.GameDataTypes = Added(types, Names(assets.DataTypes));
    assets.GameDataSchemas = Added(schemas, Names(assets.DataSchemas));
}

void UnregisterGameDataAssets(RuntimeAssets& assets)
{
    for (const std::string& name : assets.GameDataTypes)
        (void)assets.DataTypes.Unregister(name);
    for (const std::string& name : assets.GameDataSchemas)
        (void)assets.DataSchemas.Unregister(name);
    assets.GameDataTypes.clear();
    assets.GameDataSchemas.clear();
}
