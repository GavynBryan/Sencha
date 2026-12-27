#pragma once

#include "rehearsal/RehearsalScript.h"
#include "rehearsal/RehearsedCalls.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class AssetRegistry;
class PlayRecordingReader;

inline constexpr std::string_view kKeptRehearsalType = "logic.rehearsal";
inline constexpr int kKeptRehearsalVersion = 1;
inline constexpr std::string_view kKeptRehearsalExtension = ".rehearsal";

// One thing a graph did, told so that it reads the same however the graph's words change; or a verb that was asked for;
// or something a person did that came to nothing.
struct RehearsedDeed
{
    std::uint64_t Tick = 0;
    // The graph that did it, which may be one that the rehearsed one runs, and what the recording calls that use of it.
    // No asset for a verb, nor for a person.
    std::string Asset = {};
    std::string Label = {};
    std::string At = {};
    std::string Did = {};
    // Which turn of a loop it was in; null outside of any.
    JsonValue Each = {};
    bool Failed = false;
    std::optional<RehearsedCall> Verb = {};

    friend bool operator==(const RehearsedDeed& a, const RehearsedDeed& b);
};

// A rehearsal kept as a test: what was done to a graph, and all it did, which it is expected to do again.
struct KeptRehearsal
{
    RehearsalScript Script = {};
    std::vector<RehearsedDeed> Expects = {};
};

[[nodiscard]] std::vector<RehearsedDeed> RehearsedDeedsIn(const PlayRecordingReader& recording);
// Why `recording` does not hold all that was done, so that nothing can be held against it; empty when it does.
[[nodiscard]] std::string WhyNotWhole(const PlayRecordingReader& recording);
// The first thing that is not as it was expected, in words, with `tickSeconds` to a tick; empty when everything is.
[[nodiscard]] std::string FirstDifference(const std::vector<RehearsedDeed>& expected,
                                          const std::vector<RehearsedDeed>& did, double tickSeconds);

// As its file holds it, each graph by its identity as `assets` has it, so that one that moves is found again.
[[nodiscard]] std::string KeptRehearsalText(const KeptRehearsal& kept, const AssetRegistry& assets);
// None, with why, for a text that is none.
[[nodiscard]] std::optional<KeptRehearsal> ParseKeptRehearsal(std::string_view text, const AssetRegistry& assets,
                                                              std::string& error);
