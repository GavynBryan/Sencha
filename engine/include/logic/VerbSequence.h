#pragma once

#include <authored/AuthoredConditionDesc.h>
#include <core/assets/AssetRef.h>
#include <core/json/JsonValue.h>
#include <core/metadata/DataSchema.h>
#include <logic/steps/CompiledLogicSteps.h>
#include <logic/steps/LogicStepDesc.h>

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// An authored response: conditions, then steps in a line, none of which waits,
// reading the ports its producer offers. docs/gameplay/responses.md.

// What a producer offers a sequence to read, by name, as the kind of field it
// is: the producer's own fixed ports, then whatever its event's payload declares.
struct SequencePort
{
    std::string_view Name;
    DataFieldKind Kind = DataFieldKind::Entity;
    // For a vector.
    std::uint32_t VectorLength = 0;
    // For a choice: the declaration's own, valid as long as it is.
    std::span<const DataEnumChoice> Choices{};
};

[[nodiscard]] DataFieldSchema SequencePortField(const SequencePort& port);

struct VerbSequenceDesc
{
    std::vector<AuthoredConditionDesc> Conditions;
    std::vector<LogicStepDesc> Commands;
    // The slots of its own entity that they read.
    std::vector<std::string> Slots;
};

// The authored form: {"conditions": [...], "commands": [...]}. Every element is
// read even after one fails, so each problem is reported; one that cannot be read
// is kept, and a condition then never holds and a command fails in its turn.
bool ReadVerbSequence(const JsonValue& authored,
                      VerbSequenceDesc& out,
                      std::vector<AssetRef>& dependencies,
                      std::vector<std::string>& errors);

[[nodiscard]] JsonValue EmptyVerbSequence();

// Its inputs are the ports it compiled against, then the slots it reads, then what its commands answer.
struct CompiledVerbSequence
{
    std::uint16_t Ports = 0;
    std::vector<std::string> Slots;
    // The conditions that must hold, in authored order; the rest are their children.
    std::vector<std::uint16_t> Required;
    // The first step is the first command, when there is one.
    CompiledLogicSteps Table;
};
