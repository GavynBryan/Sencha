#pragma once

#include "rehearsal/RehearsalPropertySource.h"

#include <core/json/JsonValue.h>

#include <cstddef>
#include <string_view>
#include <vector>

struct AuthoringNames;
struct PropertyKeyIndex;

// What a person can make happen around a rehearsed graph: the events it listens for now, each filled in as far as the
// graph says, any other commands, and an end to what it holds.
class RehearsalHappeningsSection final : public RehearsalPropertySource
{
public:
    using RehearsalPropertySource::RehearsalPropertySource;

    // Takes up what the graph listens for now. What someone filled in is kept for when it listens for that again.
    void Follow();
    void Forget();

    [[nodiscard]] std::vector<PropertyNode> Nodes() const override;
    PropertyEditResult CommitEdit(std::string_view key, std::string_view value) override;
    PropertyEditResult Act(std::string_view key, std::string_view verb, std::string_view choice) override;

private:
    // Commands ready to be carried out.
    struct Draft
    {
        // The announcement it began as; null for the one that a person makes up.
        JsonValue Offered = {};
        JsonValue Commands = JsonValue(JsonValue::Array{});
        std::size_t Number = 0;
        bool IsListenedFor = false;
    };

    [[nodiscard]] Draft* DraftAt(const PropertyKeyIndex& key);
    [[nodiscard]] PropertyNode EventRow(const Draft& draft, const AuthoringNames& names) const;
    [[nodiscard]] PropertyNode OtherRow(const AuthoringNames& names) const;
    void AppendHolds(std::vector<PropertyNode>& nodes) const;
    void AppendDoVerbs(PropertyNode& row) const;
    PropertyEditResult Submit(const Draft& draft, bool together);
    PropertyEditResult Settle(std::size_t hold, std::string_view verb);

    std::vector<Draft> Drafts{ 1 };
    std::size_t Numbered = 0;
};
