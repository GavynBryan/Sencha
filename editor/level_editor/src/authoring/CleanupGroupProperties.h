#pragma once

#include "document/CleanupGroups.h"
#include "properties/PropertyNode.h"
#include "properties/PropertySource.h"

#include <optional>
#include <string_view>

class CommandStack;
class EditorDocument;

// Rows for a level's cleanup groups: name, trims against Main, and verbs to add
// a group and remove one. A group some brush names cannot be removed; its row
// says how many brushes name it.
[[nodiscard]] PropertyNode CleanupGroupProperties(const EditorDocument& document);

[[nodiscard]] bool IsCleanupGroupKey(std::string_view key);

// The groups after editing one row; nullopt when the row refuses the value: a
// name empty, taken, or one the Cleanup choice already offers.
[[nodiscard]] std::optional<CleanupGroups> EditCleanupGroups(const CleanupGroups& groups, std::string_view key,
                                                             std::string_view value);

// The groups after one of the rows' verbs; nullopt when refused, as removing a
// group some brush of `document` names is.
[[nodiscard]] std::optional<CleanupGroups> ActOnCleanupGroups(const EditorDocument& document, std::string_view key,
                                                              std::string_view verb);

// Sets `document`'s groups to what an edit above returned, as one undoable step:
// Refused for nullopt, Unchanged when they already are.
[[nodiscard]] PropertyEditResult ApplyCleanupGroups(EditorDocument& document, CommandStack& commands,
                                                    const std::optional<CleanupGroups>& edited);
