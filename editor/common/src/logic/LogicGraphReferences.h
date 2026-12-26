#pragma once

#include <core/json/JsonValue.h>

#include <cstdint>
#include <string_view>

// Where the parts of a graph's document name one another, found from what each kind of step declares.

enum class LogicReferenceKind : std::uint8_t
{
    Nothing,
    State,
    // A step, or a hold.
    Step,
    Slot,
    Variable,
    Parameter,
    // What a step answered, by the name it gave it.
    Answer,
};

// Everything in `where`, a graph's data or one of its states, that names `from` names `to` instead.
void ReplaceLogicReferences(JsonValue& where, LogicReferenceKind kind, std::string_view from, std::string_view to);
// Every way to the step `key` of `state` leads to `next` instead, or ends there when that is empty.
void LeadPastLogicStep(JsonValue& state, std::string_view key, std::string_view next);
