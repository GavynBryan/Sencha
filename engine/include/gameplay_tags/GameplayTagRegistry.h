#pragma once

#include <core/hash/TransparentStringHash.h>

#include <gameplay_tags/GameplayTagId.h>

#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

struct GameplayTagError
{
    std::string Message;
    std::size_t Position = 0;
};

class GameplayTagRegistry
{
public:
    GameplayTagRegistry();

    // Registers a canonical dot-separated tag name and auto-creates any missing
    // parents. Duplicate registration of the same name returns the existing id.
    [[nodiscard]] std::optional<GameplayTagId> RegisterTag(std::string_view name,
                                                           GameplayTagError* error = nullptr);

    [[nodiscard]] GameplayTagId FindTag(std::string_view name) const;

    // As RegisterTag, for a name that is only used: until it is registered, IsDeclared says so of it and of each new
    // parent.
    [[nodiscard]] std::optional<GameplayTagId> KeepTag(std::string_view name, GameplayTagError* error = nullptr);
    [[nodiscard]] bool IsDeclared(GameplayTagId id) const;
    // For a World that writes back what it read, as an editor's document does: ResolveRead keeps a name nothing
    // declares, so that saving does not lose it. Otherwise it is FindTag.
    void KeepUndeclaredReads() { KeepsUndeclaredReads = true; }
    [[nodiscard]] GameplayTagId ResolveRead(std::string_view name);

    [[nodiscard]] std::string_view GetName(GameplayTagId id) const;
    [[nodiscard]] GameplayTagId GetParent(GameplayTagId id) const;

    // Inclusive subtree test: a tag is considered a descendant of itself.
    [[nodiscard]] bool IsDescendantOf(GameplayTagId child, GameplayTagId ancestor) const;
    [[nodiscard]] std::vector<GameplayTagId> GetChildren(GameplayTagId id) const;
    [[nodiscard]] std::size_t Size() const;

    // A hash of the name: a tag's identity between machines, where ids (which
    // are registration order) mean nothing. Zero is no tag.
    [[nodiscard]] static std::uint32_t WireKeyOf(std::string_view name);
    [[nodiscard]] std::uint32_t WireKey(GameplayTagId id) const;
    // Invalid when no tag has the key, or when two registered names share it.
    [[nodiscard]] GameplayTagId FindByWireKey(std::uint32_t key) const;

    // Whether an actor holding the tag shows it to every machine that sees the
    // actor, not only to its owner: what remote presentation reads, such as a
    // weapon firing. Exact: a descendant is not marked by its parent.
    void SetReplicatedToAll(GameplayTagId id, bool replicated);
    [[nodiscard]] bool IsReplicatedToAll(GameplayTagId id) const;

    void SetProjected(GameplayTagId id, std::string_view projection);
    [[nodiscard]] std::string_view ProjectedBy(GameplayTagId id) const;

private:
    struct TagRecord
    {
        std::string Name;
        GameplayTagId Parent;
        std::vector<GameplayTagId> Children;
        bool ReplicatedToAll = false;
        std::string ProjectedBy;
        bool Declared = false;
    };

    [[nodiscard]] bool IsKnown(GameplayTagId id) const;
    [[nodiscard]] GameplayTagId EnsureSegmentPath(std::string_view canonicalName);

    std::vector<TagRecord> Tags;
    std::unordered_map<std::string, GameplayTagId, TransparentStringHash, std::equal_to<>> IdsByName;
    // Invalid where two names share a key.
    std::unordered_map<std::uint32_t, GameplayTagId> IdsByWireKey;
    bool KeepsUndeclaredReads = false;
};

// One id for each name, invalid where no tag has it, which is every name when there is no registry.
[[nodiscard]] std::vector<GameplayTagId> FindTags(const GameplayTagRegistry* registry,
                                                  std::span<const std::string> names);
