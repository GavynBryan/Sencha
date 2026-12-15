#pragma once

#include <core/identity/StrongId.h>
#include <core/json/JsonValue.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct Json5Value;

// A cleanup group a level names, by the id its brushes hold. Zero is none.
using CleanupGroupId = StrongId<struct CleanupGroupIdTag, std::uint32_t>;

// Ids from here up are the groups an instanced scene brings; a level's own never reach them.
inline constexpr std::uint32_t kImportedCleanupGroupBase = 0x80000000u;
[[nodiscard]] constexpr bool IsImportedCleanupGroup(CleanupGroupId id) { return id.Value >= kImportedCleanupGroupBase; }

// The Cleanup choice's own entries besides the level's groups; no group may take one as its name.
inline constexpr std::string_view kNewCleanupGroupChoice = "New group\xE2\x80\xA6";
[[nodiscard]] bool IsBuiltInCleanupChoice(std::string_view name);

struct CleanupGroup
{
    CleanupGroupId Id;
    std::string    Name;
    // Fits itself to Main as Detail does; without it the group ignores Main
    // and Main ignores it.
    bool TrimsAgainstMain = false;

    bool operator==(const CleanupGroup&) const = default;
};

// The level's cleanup groups, in the order the author made them. An id is
// never given to a second group while the first is listed; names are unique.
struct CleanupGroups
{
    std::vector<CleanupGroup> Groups;

    [[nodiscard]] const CleanupGroup* Find(CleanupGroupId id) const;
    [[nodiscard]] const CleanupGroup* FindByName(std::string_view name) const;
    [[nodiscard]] CleanupGroupId NextId() const;
    // The id of the group named like `group`, which is listed with a new id,
    // and its trim setting, when none is.
    CleanupGroupId IdOfNamed(const CleanupGroup& group);
    // A name no listed group has, "Group 1", "Group 2", ...
    [[nodiscard]] std::string UnusedName() const;

    bool operator==(const CleanupGroups&) const = default;
};

[[nodiscard]] JsonValue WriteCleanupGroups(const CleanupGroups& groups);
// nullopt, with `error`, for a list that is not one: a group without an id or
// name, a name the Cleanup choice already offers, or two with the same id or name.
[[nodiscard]] std::optional<CleanupGroups> ReadCleanupGroups(const JsonValue& json, std::string& error);

// The groups a document's settings object lists; none when it lists none.
[[nodiscard]] std::optional<CleanupGroups> ReadCleanupGroupsSetting(const Json5Value& settings, std::string& error);
