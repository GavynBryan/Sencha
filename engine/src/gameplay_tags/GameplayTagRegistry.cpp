#include <gameplay_tags/GameplayTagRegistry.h>

#include <core/hash/Fnv1a.h>

#include <algorithm>
#include <cctype>

namespace
{
    // Inlined into the hierarchy walk, which a call through the exported IsKnown would slow per step.
    template <typename Records>
    bool Indexes(const Records& records, GameplayTagId id)
    {
        return id.IsValid() && id.Value < records.size();
    }

    bool IsValidSegmentCharacter(char c)
    {
        const unsigned char ch = static_cast<unsigned char>(c);
        return std::isalnum(ch) || c == '_';
    }

    bool ValidateGameplayTagName(std::string_view name, GameplayTagError* error)
    {
        if (name.empty())
        {
            if (error)
            {
                error->Message = "Gameplay tag name must not be empty";
                error->Position = 0;
            }
            return false;
        }

        bool previousWasDot = true;
        for (std::size_t i = 0; i < name.size(); ++i)
        {
            const char c = name[i];
            if (c == '.')
            {
                if (previousWasDot)
                {
                    if (error)
                    {
                        error->Message = "Gameplay tag names cannot contain empty segments";
                        error->Position = i;
                    }
                    return false;
                }

                previousWasDot = true;
                continue;
            }

            if (!IsValidSegmentCharacter(c))
            {
                if (error)
                {
                    error->Message = "Gameplay tag names may only contain letters, digits, '_' and '.'";
                    error->Position = i;
                }
                return false;
            }

            previousWasDot = false;
        }

        if (previousWasDot)
        {
            if (error)
            {
                error->Message = "Gameplay tag names cannot end with '.'";
                error->Position = name.size() - 1;
            }
            return false;
        }

        return true;
    }
}

GameplayTagRegistry::GameplayTagRegistry()
{
    Tags.push_back(TagRecord{});
}

std::optional<GameplayTagId> GameplayTagRegistry::RegisterTag(std::string_view name,
                                                              GameplayTagError* error)
{
    const std::optional<GameplayTagId> tag = KeepTag(name, error);
    // A declared tag's parents are declared.
    for (GameplayTagId each = tag.value_or(GameplayTagId{}); each.IsValid() && !Tags[each.Value].Declared;
         each = Tags[each.Value].Parent)
        Tags[each.Value].Declared = true;
    return tag;
}

std::optional<GameplayTagId> GameplayTagRegistry::KeepTag(std::string_view name, GameplayTagError* error)
{
    if (!ValidateGameplayTagName(name, error))
        return std::nullopt;

    auto existing = IdsByName.find(name);
    if (existing != IdsByName.end())
        return existing->second;

    return EnsureSegmentPath(name);
}

bool GameplayTagRegistry::IsDeclared(GameplayTagId id) const
{
    return IsKnown(id) && Tags[id.Value].Declared;
}

GameplayTagId GameplayTagRegistry::FindTag(std::string_view name) const
{
    auto it = IdsByName.find(name);
    return it == IdsByName.end() ? GameplayTagId{} : it->second;
}

GameplayTagId GameplayTagRegistry::ResolveRead(std::string_view name)
{
    return KeepsUndeclaredReads ? KeepTag(name).value_or(GameplayTagId{}) : FindTag(name);
}

std::string_view GameplayTagRegistry::GetName(GameplayTagId id) const
{
    if (!IsKnown(id))
        return {};

    return Tags[id.Value].Name;
}

GameplayTagId GameplayTagRegistry::GetParent(GameplayTagId id) const
{
    if (!IsKnown(id))
        return {};

    return Tags[id.Value].Parent;
}

bool GameplayTagRegistry::IsDescendantOf(GameplayTagId child, GameplayTagId ancestor) const
{
    if (!Indexes(Tags, child) || !Indexes(Tags, ancestor))
        return false;

    for (GameplayTagId current = child; current.IsValid(); current = Tags[current.Value].Parent)
    {
        if (current == ancestor)
            return true;
    }

    return false;
}

std::vector<GameplayTagId> GameplayTagRegistry::GetChildren(GameplayTagId id) const
{
    if (!IsKnown(id))
        return {};

    return Tags[id.Value].Children;
}

std::size_t GameplayTagRegistry::Size() const
{
    return Tags.size() - 1;
}

bool GameplayTagRegistry::IsKnown(GameplayTagId id) const
{
    return Indexes(Tags, id);
}

GameplayTagId GameplayTagRegistry::EnsureSegmentPath(std::string_view canonicalName)
{
    GameplayTagId parent;
    GameplayTagId current;
    std::size_t segmentEnd = 0;

    while (segmentEnd != std::string_view::npos)
    {
        segmentEnd = canonicalName.find('.', segmentEnd + (segmentEnd == 0 ? 0 : 1));
        const std::string path(canonicalName.substr(0, segmentEnd));

        auto it = IdsByName.find(path);
        if (it != IdsByName.end())
        {
            current = it->second;
            parent = current;
            continue;
        }

        current = GameplayTagId{ static_cast<std::uint32_t>(Tags.size()) };
        Tags.push_back(TagRecord{
            .Name = path,
            .Parent = parent,
            .Children = {},
            .ReplicatedToAll = false,
            .ProjectedBy = {},
            .Declared = false,
        });
        IdsByName.emplace(Tags.back().Name, current);
        const auto [key, inserted] = IdsByWireKey.emplace(WireKeyOf(Tags.back().Name), current);
        if (!inserted)
            key->second = GameplayTagId{};

        if (parent.IsValid())
            Tags[parent.Value].Children.push_back(current);

        parent = current;
    }

    return current;
}

std::uint32_t GameplayTagRegistry::WireKeyOf(std::string_view name)
{
    return NameWireKey(name);
}

std::uint32_t GameplayTagRegistry::WireKey(GameplayTagId id) const
{
    return IsKnown(id) ? WireKeyOf(Tags[id.Value].Name) : 0u;
}

GameplayTagId GameplayTagRegistry::FindByWireKey(std::uint32_t key) const
{
    const auto it = IdsByWireKey.find(key);
    return it != IdsByWireKey.end() ? it->second : GameplayTagId{};
}

void GameplayTagRegistry::SetReplicatedToAll(GameplayTagId id, bool replicated)
{
    if (IsKnown(id))
        Tags[id.Value].ReplicatedToAll = replicated;
}

bool GameplayTagRegistry::IsReplicatedToAll(GameplayTagId id) const
{
    return IsKnown(id) && Tags[id.Value].ReplicatedToAll;
}

void GameplayTagRegistry::SetProjected(GameplayTagId id, std::string_view projection)
{
    if (IsKnown(id))
        Tags[id.Value].ProjectedBy = std::string(projection);
}

std::string_view GameplayTagRegistry::ProjectedBy(GameplayTagId id) const
{
    return IsKnown(id) ? std::string_view(Tags[id.Value].ProjectedBy) : std::string_view{};
}

std::vector<GameplayTagId> FindTags(const GameplayTagRegistry* registry, std::span<const std::string> names)
{
    std::vector<GameplayTagId> tags(names.size());
    if (registry != nullptr)
        std::ranges::transform(names, tags.begin(), [&](const std::string& name) { return registry->FindTag(name); });
    return tags;
}
