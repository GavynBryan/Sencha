#include <core/assets/AssetStager.h>

#include <utility>

bool AssetStaging::GoWithout(AssetRef declared, std::string path)
{
    if (std::erase(OptionalDependencies, declared) == 0)
        return false;
    std::erase(Dependencies, declared);
    Sources.push_back(std::move(path));
    return true;
}
