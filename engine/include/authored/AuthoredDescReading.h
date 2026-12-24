#pragma once

#include <core/assets/AssetRef.h>
#include <core/json/JsonValue.h>

#include <span>
#include <string>
#include <string_view>
#include <vector>

// What reading authored JSON gathers on the way: every asset it names, and every
// problem, each saying where. Reading goes on after a problem, so all are reported.
struct AuthoredDescReading
{
    std::vector<AssetRef>& Dependencies;
    std::vector<std::string>& Errors;
    // Each slot named, once; for whoever asks.
    std::vector<std::string>* Slots = nullptr;

    // Reports `message` at `where`, and answers false for a reader to return.
    bool Refuse(std::string_view where, std::string_view message) const;

    // Each of these answers false once it has reported.
    bool OnlyMembers(const JsonValue& object, std::span<const std::string_view> allowed,
                     std::span<const std::string_view> alsoAllowed, std::string_view where) const;
    bool OnlyMembers(const JsonValue& object, std::span<const std::string_view> allowed, std::string_view where) const
    {
        return OnlyMembers(object, allowed, {}, where);
    }
    // `noun` is what the name is of: "a port".
    bool Name(const JsonValue& object, std::string_view member, std::string_view noun, std::string_view where,
              std::string& out) const;
    // The same, for a member that may be left out.
    bool OptionalName(const JsonValue& object, std::string_view member, std::string_view noun, std::string_view where,
                      std::string& out) const;
    // A list of names, or nothing.
    bool Names(const JsonValue* authored, std::string_view where, std::vector<std::string>& out) const;
};

// The text under `member`; empty when there is none.
[[nodiscard]] std::string AuthoredTextMember(const JsonValue& object, std::string_view member);
