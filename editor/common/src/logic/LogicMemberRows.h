#pragma once

#include "logic/LogicStepPlace.h"
#include "properties/PropertyNode.h"

#include <core/json/JsonValue.h>
#include <logic/steps/LogicStepMember.h>

#include <span>
#include <string>
#include <string_view>

// The members authored logic is written with as properties, laid out from their declarations alone, so a new
// kind of step needs nothing here. Keys follow the members: "arguments.speed.value".

struct LogicMembers
{
    // The one that says what kind of thing it is, which is never left out; null for a thing of one kind.
    const LogicStepMember* What = nullptr;
    std::span<const LogicStepMember> Others;
    const LogicStepPlace& Place;
    // What can be read there.
    const AuthoringNames& Names;
};

// Rows for each, keyed "<key>.<member>".
void AppendLogicMemberRows(const std::string& key, const JsonValue& owner, const LogicMembers& members,
                           PropertyNode& into);
// False when refused, whatever `owner` then holds.
[[nodiscard]] bool SetLogicMember(JsonValue& owner, const LogicMembers& members, std::string_view key,
                                  std::string_view value);
[[nodiscard]] bool ActOnLogicMember(JsonValue& owner, const LogicMembers& members, std::string_view key,
                                    std::string_view verb, std::string_view choice);
// Adds what cannot be left out, each starting at the likeliest there is.
void StartLogicMembers(JsonValue& owner, const LogicMembers& members);
