#pragma once

#include <authored/AuthoredCondition.h>
#include <authored/AuthoredConditionDesc.h>
#include <authored/AuthoredQueryRegistry.h>
#include <authored/AuthoredValueDesc.h>
#include <authored/VerbBindingCompiler.h>
#include <core/metadata/DataSchema.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class World;

// What values and conditions resolve against.
struct AuthoredValueEnvironment
{
    VerbBindingEnvironment Bindings;
    const AuthoredQueryRegistry* Queries = nullptr;
    // Whose component identities an entity condition names.
    const World* Components = nullptr;
};

// One thing a value may read by name, the kind of field it is, and the input it is read at (AuthoredInputs).
struct AuthoredName
{
    AuthoredNameKind Kind = AuthoredNameKind::Port;
    std::string Name;
    DataFieldSchema Field;
    std::uint16_t Input = kNoAuthoredInput;
};

// Resolves authored values and conditions against one World and one list of names,
// adding conditions to `table`. Each answers false, or an unresolved condition, once
// it has reported why.
class AuthoredValueCompiler
{
public:
    AuthoredValueCompiler(const AuthoredValueEnvironment& environment, std::span<const AuthoredName> names,
                          std::vector<CompiledAuthoredCondition>& table, std::vector<std::string>& diagnostics)
        : Env(environment)
        , Names(names)
        , Conditions(table)
        , Diagnostics(diagnostics)
    {
    }

    // Which names can be read from here on, one flag each: what no earlier step has made cannot.
    void SetReadable(std::vector<bool> readable) { Readable = std::move(readable); }
    // The same for what is kept in one input.
    void SetInputReadable(std::uint16_t input, bool readable);

    // What `desc` gives must be what `expected` takes.
    bool Value(const AuthoredValueDesc& desc, const DataFieldSchema& expected, const std::string& where,
               CompiledAuthoredValue& out);
    // The same, for a use that takes one kind of value; `noun` says which: "an entity".
    bool ValueOfKind(const AuthoredValueDesc& desc, DataFieldKind kind, std::string_view noun, const std::string& where,
                     CompiledAuthoredValue& out);

    // Adds `desc` to the table after its children, and answers where it is.
    std::uint16_t Condition(const AuthoredConditionDesc& desc, const std::string& where);
    // Each of `desc` in turn, called by `noun` and its number: "condition 2".
    [[nodiscard]] std::vector<std::uint16_t> EachCondition(std::span<const AuthoredConditionDesc> desc,
                                                           std::string_view noun);
    std::uint16_t AddCondition(CompiledAuthoredCondition condition);
    // Whether each of `conditions`, and every part of it, resolved.
    [[nodiscard]] bool AllResolved(std::span<const std::uint16_t> conditions) const;

    // Invalid, once reported, when the World has no such component.
    [[nodiscard]] ComponentId ComponentOf(std::string_view identity, std::string_view where);
    // Null, once reported, when there is no such name to read here.
    [[nodiscard]] const AuthoredName* Find(const AuthoredNameDesc& name, std::string_view where);

    [[nodiscard]] const AuthoredValueEnvironment& Environment() const { return Env; }
    bool Report(std::string_view where, std::string_view message);

private:
    // Compiles a value that is not a constant, and answers what kind of value it reads.
    [[nodiscard]] std::optional<DataFieldSchema> Produced(const AuthoredValueDesc& desc, const std::string& where,
                                                          CompiledAuthoredValue& out);
    [[nodiscard]] std::optional<DataFieldSchema> FromName(const AuthoredValueDesc& desc, const std::string& where,
                                                          CompiledAuthoredValue& out);
    [[nodiscard]] std::optional<DataFieldSchema> FromQuery(const AuthoredValueDesc& desc, const std::string& where,
                                                           CompiledAuthoredValue& out);
    [[nodiscard]] const AuthoredQueryDefinition* FindQuery(const std::string& name, std::string_view where,
                                                           AuthoredQueryHandle& handle);
    bool QueryArguments(const AuthoredQueryDefinition& query, const std::vector<AuthoredArgumentDesc>& given,
                        const std::string& where, std::vector<CompiledAuthoredValue>& out);
    // A modifier acts on the kind of value it is given.
    bool Modifiers(const AuthoredValueDesc& desc, const DataFieldSchema& field, const std::string& where,
                   CompiledAuthoredValue& out);
    bool Tags(const GameplayTagQueryNames& names, std::string_view where, GameplayTagQuery& out);

    bool EntityCondition(const AuthoredConditionDesc& desc, const std::string& where, CompiledAuthoredCondition& out);
    bool TagCondition(const AuthoredConditionDesc& desc, const std::string& where, CompiledAuthoredCondition& out);
    bool QueryCondition(const AuthoredConditionDesc& desc, const std::string& where, CompiledAuthoredCondition& out);
    bool Comparison(const AuthoredConditionDesc& desc, const std::string& where, CompiledAuthoredCondition& out);
    bool ComparedWith(const AuthoredComparisonDesc& desc, const DataFieldSchema& subject, const std::string& where,
                      CompiledAuthoredComparison& out);

    const AuthoredValueEnvironment& Env;
    std::span<const AuthoredName> Names;
    std::vector<CompiledAuthoredCondition>& Conditions;
    std::vector<std::string>& Diagnostics;
    std::vector<bool> Readable;
    std::uint32_t QueryDepth = 0;
};
