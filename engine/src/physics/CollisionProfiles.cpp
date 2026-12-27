#include <physics/CollisionProfiles.h>

#include <ecs/World.h>
#include <world/serialization/NamedIdVocabulary.h>

#include <algorithm>
#include <format>

CollisionProfiles::CollisionProfiles()
    : Channels{ "World", "Prop", "Character", "Shot", "Sight", "Debris", {}, {} }
    , Entries{ { "World", kWorldCollision },
               { "Prop", kPropCollision },
               { "Character", kCharacterCollision },
               { "Shot", kShotQuery },
               { "Sight", kSightQuery },
               { "Debris", kDebrisCollision } }
{
}

bool CollisionProfiles::AddChannel(std::string_view name, std::string& refusal)
{
    if (name.empty())
    {
        refusal = "a channel needs a name";
        return false;
    }
    if (std::ranges::find(Channels, name) != Channels.end())
        return true;
    if (Channels.size() == kCollisionChannelCount)
    {
        refusal = std::format("'{}' finds no channel left: a game has {}", name,
                              kCollisionChannelCount - kFirstGameCollisionChannel);
        return false;
    }
    Channels.emplace_back(name);
    return true;
}

bool CollisionProfiles::ChannelsNamed(std::span<const std::string> names, std::uint32_t& mask,
                                      std::string& refusal) const
{
    mask = 0;
    for (const std::string& name : names)
    {
        const auto channel = name.empty() ? Channels.end() : std::ranges::find(Channels, name);
        if (channel == Channels.end())
        {
            refusal = std::format("names channel '{}', which is not declared", name);
            return false;
        }
        mask |= 1u << static_cast<std::uint32_t>(channel - Channels.begin());
    }
    return true;
}

bool CollisionProfiles::AddProfile(std::string_view name, std::span<const std::string> is,
                                   std::span<const std::string> meets, std::string& refusal)
{
    if (name.empty())
    {
        refusal = "a profile needs a name";
        return false;
    }
    CollisionFilter filter;
    std::string why;
    if (ChannelsNamed(is, filter.Is, why) && ChannelsNamed(meets, filter.Meets, why))
    {
        const CollisionProfile* held = Find(Find(name));
        if (held == nullptr)
            Entries.push_back({ std::string(name), filter });
        if (held == nullptr || held->Filter == filter)
            return true;
        why = "is already a profile that differs";
    }
    refusal = std::format("profile '{}' {}", name, why);
    return false;
}

CollisionProfileId CollisionProfiles::Find(std::string_view name) const
{
    const auto entry = std::ranges::find(Entries, name, &CollisionProfile::Name);
    return entry == Entries.end() || name.empty()
        ? CollisionProfileId{}
        : CollisionProfileId{ static_cast<std::uint32_t>(entry - Entries.begin()) + 1 };
}

const CollisionProfile* CollisionProfiles::Find(CollisionProfileId id) const
{
    return id.IsValid() && id.Value <= Entries.size() ? &Entries[id.Value - 1] : nullptr;
}

CollisionFilter CollisionProfiles::FilterOr(CollisionProfileId id, CollisionFilter derived) const
{
    const CollisionProfile* profile = Find(id);
    return profile != nullptr ? profile->Filter : derived;
}

const CollisionProfiles& CollisionProfilesOf(const World& world)
{
    static const CollisionProfiles engine;
    const CollisionProfiles* own = world.TryGetResource<CollisionProfiles>();
    return own != nullptr ? *own : engine;
}

namespace
{
std::uint32_t FindProfile(const World& world, std::string_view name)
{
    return CollisionProfilesOf(world).Find(name).Value;
}
}

const NamedIdVocabulary& NamedIdField<CollisionProfileId>::Vocabulary()
{
    static const NamedIdVocabulary vocabulary{
        .Label = "collision profile",
        .Kind = Kind,
        .DataSubtype = {},
        .NameOf = [](const World& world, std::uint32_t id) -> std::string_view {
            const CollisionProfile* profile = CollisionProfilesOf(world).Find(CollisionProfileId{ id });
            return profile != nullptr ? std::string_view(profile->Name) : std::string_view{};
        },
        .Find = FindProfile,
        .Resolve = [](World& world, std::string_view name) { return FindProfile(world, name); },
        .Names = [](const World& world, std::vector<std::string_view>& out) {
            for (const CollisionProfile& profile : CollisionProfilesOf(world).Profiles())
                out.push_back(profile.Name);
        },
        .WireKey = nullptr,
        .FromWireKey = nullptr,
    };
    return vocabulary;
}
