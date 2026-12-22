#include <app/GameDataAssets.h>

#include <app/Game.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/logging/Logger.h>

#include <algorithm>
#include <iterator>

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
    std::ranges::copy(Added(types, Names(assets.DataTypes)), std::back_inserter(assets.GameDataTypes));
    std::ranges::copy(Added(schemas, Names(assets.DataSchemas)), std::back_inserter(assets.GameDataSchemas));
}

std::vector<std::string> UnregisterGameDataAssets(RuntimeAssets& assets, const Logger& log)
{
    std::vector<std::string> held;
    for (const std::string& name : assets.GameDataTypes)
    {
        if (!assets.DataTypes.Unregister(name) && assets.DataTypes.Find(name) != nullptr)
        {
            log.Error("data type '{}' still has values loaded as its module unloads", name);
            held.push_back(name);
        }
    }
    const auto isHeld = [&](const std::string& name) { return std::ranges::find(held, name) != held.end(); };
    for (const std::string& name : assets.GameDataSchemas)
    {
        if (!isHeld(name))
            (void)assets.DataSchemas.Unregister(name);
    }
    assets.GameDataTypes = held;
    std::erase_if(assets.GameDataSchemas, [&](const std::string& name) { return !isHeld(name); });
    return held;
}
