#pragma once

#include <authored/AuthoredValue.h>
#include <core/json/JsonValue.h>

#include <algorithm>
#include <compare>
#include <cstddef>
#include <format>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

// A verb, or a query, given something: `Given` as RehearsalStandIns::ArgumentsText has it, which is empty for nothing.
// Without it, the verb or query whatever it is given.
struct RehearsedCall
{
    std::string Name;
    std::optional<std::string> Given = {};

    [[nodiscard]] bool Covers(const RehearsedCall& call) const
    {
        return Name == call.Name && (!Given || Given == call.Given);
    }

    // "damage.apply (target gate, amount 1)".
    [[nodiscard]] std::string Text() const
    {
        return Given.value_or("").empty() ? Name : std::format("{} ({})", Name, *Given);
    }

    friend auto operator<=>(const RehearsedCall&, const RehearsedCall&) = default;
};

// What was decided about calls, until something else is.
template <typename Decision>
class DecisionsByCall
{
public:
    void Decide(const RehearsedCall& call, Decision decision) { Decided.insert_or_assign(call, std::move(decision)); }
    void Forget(const RehearsedCall& call) { Decided.erase(call); }

    // Null when nothing was decided for just this.
    [[nodiscard]] const Decision* ForJust(const RehearsedCall& call) const
    {
        const auto found = Decided.find(call);
        return found != Decided.end() ? &found->second : nullptr;
    }
    // What was decided for just this comes before what was for whatever it is given. Null for neither.
    [[nodiscard]] const Decision* For(const RehearsedCall& call) const
    {
        const Decision* just = ForJust(call);
        return just != nullptr ? just : ForJust({ .Name = call.Name });
    }

private:
    std::map<RehearsedCall, Decision> Decided;
};

// What a query, or a verb, is to answer: as the graph gets it, and as a person wrote it.
struct RehearsedAnswer
{
    AuthoredValue Value;
    JsonValue Written;
};

// Calls a rehearsal has seen, each once, in the order they first came: up to so many, past which it only tells that
// there were more. An `Entry` has the call as its `Call`.
template <typename Entry>
class RehearsedCallList
{
public:
    static constexpr std::size_t kMost = 128;

    // The entry about the same call, which is `entry` for one that is new. Null for one too many.
    Entry* Note(Entry entry)
    {
        const auto known = std::ranges::find(Kept, entry.Call, &Entry::Call);
        if (known != Kept.end())
            return &*known;
        IsOver = Kept.size() == kMost;
        return IsOver ? nullptr : &Kept.emplace_back(std::move(entry));
    }

    [[nodiscard]] std::span<const Entry> All() const { return Kept; }
    [[nodiscard]] std::span<Entry> All() { return Kept; }
    [[nodiscard]] bool HadMore() const { return IsOver; }

private:
    std::vector<Entry> Kept;
    bool IsOver = false;
};
