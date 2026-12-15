#pragma once

#include <core/identity/StrongId.h>
#include <core/json/JsonValue.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// A cleanup group a level names, by the id its brushes hold. Zero is none.
using CleanupGroupId = StrongId<struct CleanupGroupIdTag, std::uint32_t>;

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
    // A name no listed group has, "Group 1", "Group 2", ...
    [[nodiscard]] std::string UnusedName() const;

    bool operator==(const CleanupGroups&) const = default;
};

[[nodiscard]] JsonValue WriteCleanupGroups(const CleanupGroups& groups);
// nullopt, with `error`, for a list that is not one: a group without an id or
// name, or two with the same id or name.
[[nodiscard]] std::optional<CleanupGroups> ReadCleanupGroups(const JsonValue& json, std::string& error);
