#pragma once

#include <authored/AuthoredDescReading.h>
#include <authored/VerbBinding.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// A value as content writes it: World-independent, and compiled against one World
// by AuthoredValueCompiler. docs/gameplay/authored-api.md, "Values and conditions".

enum class AuthoredValueForm : std::uint8_t
{
    // A verb-binding constant: {const}, {tag}, {data}, {asset}, {entity}, or a bare number or bool.
    Constant,
    // Read by name from whoever is asking: {port}, {slot}, {variable}, {result}.
    Named,
    // {query: name, arguments: {...}, member: name}, asked when it is read.
    Query,
};

// What a name is the name of. Each is a member an author writes.
enum class AuthoredNameKind : std::uint8_t
{
    // What the producer offers: its own entity, or a field of the event it answers.
    Port,
    // An entity a placement gives a graph.
    Slot,
    // What a graph keeps while it runs.
    Variable,
    // What an earlier step answered.
    Result,
};

struct AuthoredNameDesc
{
    AuthoredNameKind Kind = AuthoredNameKind::Port;
    std::string Name;
};

struct AuthoredArgumentDesc;

struct AuthoredValueDesc
{
    AuthoredValueForm Form = AuthoredValueForm::Constant;
    VerbBindingArgument Constant;
    // Named.
    AuthoredNameDesc Named;
    // Query.
    std::string Query;
    std::vector<AuthoredArgumentDesc> Arguments;
    // The member of a record the value is; empty for the whole of it.
    std::string Member;
    // A vector given in this entity's frame, turned into world space.
    std::optional<AuthoredNameDesc> Frame;
    std::optional<double> Scale;

    [[nodiscard]] bool IsPlainConstant() const { return Form == AuthoredValueForm::Constant && !Frame && !Scale; }
};

struct AuthoredArgumentDesc
{
    std::string Key;
    AuthoredValueDesc Value;
};

[[nodiscard]] AuthoredValueDesc NamedValueDesc(AuthoredNameKind kind, std::string name);

bool ReadAuthoredValue(const JsonValue& authored, std::string_view where, AuthoredValueDesc& out,
                       const AuthoredDescReading& reading);

// `member` is an object of values by argument name, or is not there. One that cannot be read is left out.
bool ReadAuthoredArguments(const JsonValue& authored, std::string_view member, std::string_view where,
                           std::vector<AuthoredArgumentDesc>& out, const AuthoredDescReading& reading);
