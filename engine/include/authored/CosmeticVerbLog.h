#pragma once

#include <authored/AuthoredValue.h>
#include <authored/VerbId.h>
#include <world/GravityFrame.h>

#include <cstddef>
#include <cstdint>
#include <vector>

class World;

struct CosmeticVerbRecord
{
    VerbId Verb;
    AuthoredArguments Arguments;
    std::uint64_t Tick = 0;
    // The frame the verb was shown with here, and is shown with on the machines it is sent to.
    ::GravityFrame GravityFrame{};
};

// `arguments` for another machine to read: an entity the level placed goes by its placed identity, which names it on
// every machine and after it is destroyed here. Without a world every entity is kept as it is.
[[nodiscard]] AuthoredArguments WithPlacedIdentities(const World* world, const AuthoredArguments& arguments);

// Cosmetic verbs the authority's own producers ran, for the machines that do not run those producers.
// VerbDispatcher fills it; whoever sends them empties it.
class CosmeticVerbLog
{
public:
    static constexpr std::size_t kCapacity = 128;

    // Past kCapacity it keeps what it has and counts this one.
    void Record(const World* world, VerbId verb, const AuthoredArguments& arguments, std::uint64_t tick,
                const GravityFrame& gravityFrame);

    [[nodiscard]] std::vector<CosmeticVerbRecord>& Records() { return Entries; }
    [[nodiscard]] const std::vector<CosmeticVerbRecord>& Records() const { return Entries; }
    // How many were refused since this was last asked.
    [[nodiscard]] std::uint64_t TakeRefused();
    void Clear() { Entries.clear(); }

private:
    std::vector<CosmeticVerbRecord> Entries;
    std::uint64_t Refused = 0;
};
