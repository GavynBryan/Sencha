#pragma once

#include <authored/AuthoredValue.h>
#include <core/json/JsonValue.h>
#include <core/metadata/DataSchema.h>
#include <logic/steps/LogicStepCompiler.h>

#include <optional>
#include <string>
#include <vector>

class RehearsalStandIns;
class World;

// Values a person writes while a graph is rehearsed, as content writes them, with each stand-in read as a slot by its
// label.
class RehearsedValues
{
public:
    RehearsedValues(const World& world, const LogicStepEnvironment& environment, const RehearsalStandIns& standIns)
        : Entities(world)
        , Environment(environment)
        , StandIns(standIns)
    {
    }

    // None, once reported, for what `field` does not take.
    [[nodiscard]] std::optional<AuthoredValue> Read(const JsonValue& authored, const DataFieldSchema& field,
                                                    std::vector<std::string>& problems) const;
    // As content would write it. None for a value of several parts, and for an entity that is no stand-in.
    [[nodiscard]] std::optional<JsonValue> Written(const AuthoredValue& value) const;
    // What a field starts at in an editor, for one that nobody gave. No entity.
    [[nodiscard]] AuthoredValue StartingValueOf(const DataFieldSchema& field) const;

private:
    const World& Entities;
    const LogicStepEnvironment& Environment;
    const RehearsalStandIns& StandIns;
};
