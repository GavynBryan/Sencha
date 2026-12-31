#pragma once

#include <ecs/EntityId.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

class World;

// Ticks of held motion a predicting client keeps: as many as the commands it
// keeps to replay (net/PawnCommandRing.h), which prediction holds equal.
inline constexpr std::size_t kHeldMotionHistoryTicks = 64;

// Every kind's holds on one character (movement/HeldMotionKinds.h), as bytes in
// `holds`, whose room is kept for the next copy.
void CopyHeldMotion(const World& world, EntityId character, std::vector<std::byte>& holds);
// Puts back what CopyHeldMotion copied from the same character. Writes only a
// kind whose holds changed, so a replay marks no column it leaves as it was.
void PutBackHeldMotion(World& world, EntityId character, std::span<const std::byte> holds);

//=============================================================================
// HeldMotionHistory
//
// What held a predicted character's motion on each of its recent ticks.
//
// The holds are what a holder asked for, and a holder -- an ability, a contact
// line -- is not run again when a correction replays the ticks the authority
// has not answered. So the client keeps what each live tick's step
// was given, under the tick its own simulation names, and the replay steps each
// tick with what held it then: a burst taken after the acknowledged tick is not
// run before it, and one let go of is run up to where it was.
//
// A World resource every movement World has. Only the character the World
// predicts is recorded (world/SimulationTimeline.h), so the authority keeps
// nothing.
//=============================================================================
class HeldMotionHistory
{
public:
    // Keeps what holds `character` on `tick`, and how far it had run, before that tick's step.
    void Record(const World& world, EntityId character, std::uint64_t tick);
    // Puts back what held `character` on `tick`; false when that tick is not kept.
    bool Restore(World& world, EntityId character, std::uint64_t tick) const;
    // As a replay steps `tick`, after the holds of that tick are back: a hold the
    // progress the authority sent does not know -- the two machines took it under
    // different ticks, or the authority never took it -- runs on from how far this
    // client had run it, so the replay does as the client predicted. A hold taken
    // on `tick` itself has run nowhere yet, and begins there.
    void KeepOwnProgress(World& world, EntityId character, std::uint64_t tick) const;

private:
    struct Entry
    {
        EntityId Character;
        std::uint64_t Tick = 0;
        bool Kept = false;
        std::vector<std::byte> Holds;
        std::vector<std::byte> Progress;
    };

    [[nodiscard]] const Entry* Find(EntityId character, std::uint64_t tick) const;

    std::array<Entry, kHeldMotionHistoryTicks> Entries{};
};
