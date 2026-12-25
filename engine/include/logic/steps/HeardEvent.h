#pragma once

#include <authored/AuthoredConditionDesc.h>
#include <authored/AuthoredEventRegistry.h>
#include <authored/AuthoredValueCompiler.h>
#include <authored/AuthoredValueDesc.h>
#include <core/metadata/DataSchema.h>

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The event a step or a state's exit waits to hear, and what must be true of it.

inline constexpr std::array<std::string_view, 5> kHeardEventMembers = { "at", "anywhere", "with", "when", "as" };

struct HeardEventDesc
{
    std::string Event;
    // Where it happens: the graph's own entity unless it says another, or anywhere.
    std::optional<AuthoredValueDesc> At;
    bool Anywhere = false;
    // Fields of its payload that must have these values.
    std::vector<AuthoredArgumentDesc> With;
    std::vector<AuthoredConditionDesc> When;
};

struct CompiledHeardEvent
{
    AuthoredEventHandle Event;
    bool Anywhere = false;
    CompiledAuthoredValue At;
    // Asked once its payload is where `Payload` says, as one record.
    std::vector<std::uint16_t> When;
    // The first of them say which event it is, the rest on what terms it is taken.
    std::uint16_t Fields = 0;
    std::uint16_t Payload = kNoAuthoredInput;
    std::uint16_t InstigatorMember = kNoAuthoredMember;
};

// `member` names the event.
bool ReadHeardEvent(const JsonValue& authored, std::string_view member, std::string_view where, HeardEventDesc& out,
                    const AuthoredDescReading& reading);

// Its payload, as the record steps read from it.
[[nodiscard]] std::optional<DataFieldSchema> HeardEventPayload(const HeardEventDesc& desc,
                                                               const AuthoredEventRegistry* events);

[[nodiscard]] inline std::span<const std::uint16_t> TermsOf(const CompiledHeardEvent& heard)
{
    return std::span(heard.When).subspan(heard.Fields);
}

bool CompileHeardEvent(const HeardEventDesc& desc, const std::string& where, std::uint16_t payload,
                       AuthoredValueCompiler& values, const AuthoredEventRegistry* events, CompiledHeardEvent& out);
