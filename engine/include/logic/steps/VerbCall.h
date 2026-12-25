#pragma once

#include <authored/AuthoredValueCompiler.h>
#include <authored/AuthoredValueDesc.h>
#include <authored/VerbBinding.h>
#include <authored/VerbRegistry.h>

#include <string>
#include <string_view>
#include <vector>

// A verb and its arguments, as a step runs it at once or holds it.

struct VerbCallDesc
{
    std::string Verb;
    std::vector<AuthoredArgumentDesc> Arguments;
};

struct CompiledVerbCall
{
    CompiledVerbBinding Binding;
    // One for each binding input, in the binding's order.
    std::vector<CompiledAuthoredValue> Inputs;
};

// `member` names the verb; its arguments are under "arguments".
bool ReadVerbCall(const JsonValue& authored, std::string_view member, std::string_view where, VerbCallDesc& out,
                  const AuthoredDescReading& reading);

// The verb it calls, or null once it has reported why it cannot.
const VerbDefinition* CompileVerbCall(const VerbCallDesc& desc, VerbKind kind, const std::string& where,
                                      AuthoredValueCompiler& values, CompiledVerbCall& out);
