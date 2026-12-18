#pragma once

#include <assets/data/DataAssetTypeRegistry.h>
#include <core/metadata/DataSchema.h>

#include <string>
#include <string_view>
#include <vector>

class CollisionProfiles;

// A game's collision channels and profiles, written down as content. RuntimeContent
// declares them when content is published (docs/physics/collision-channels.md).

inline constexpr std::string_view kCollisionProfileDeclarationsType = "physics.collision_profiles";

struct CollisionProfileDeclaration
{
    std::string Name;
    std::vector<std::string> Is;
    std::vector<std::string> Meets;
};

struct CollisionProfileDeclarations
{
    std::vector<std::string> Channels;
    std::vector<CollisionProfileDeclaration> Profiles;
};

void RegisterCollisionProfileDeclarations(DataAssetTypeRegistry& types, DataSchemaRegistry& schemas);

// Every channel, then every profile, so a profile may name a channel declared after it.
// Appends one message per name `profiles` refuses.
void DeclareCollisionProfiles(const CollisionProfileDeclarations& declarations, CollisionProfiles& profiles,
                              std::vector<std::string>& errors);
