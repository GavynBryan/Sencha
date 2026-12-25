#pragma once

#include <core/metadata/EnumSchema.h>
#include <ecs/EntityId.h>
#include <world/LevelReference.h>
#include <zone/ZoneId.h>
#include <zone/ZoneStateStore.h>

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

class Engine;
class World;

enum class LevelChangeStatus : std::uint8_t
{
    Idle,
    // Accepted; carried out at the next zone-residency phase.
    Pending,
    Loading,
    Resident,
    // Resident, and every participant whose body the change let go has one again.
    BodiesRestored,
    Failed,
};

enum class LevelChangeAdmission : std::uint8_t
{
    Accepted,
    Busy,
    NotCooked,
    NotAuthority,
    InSession,
};

template<>
struct EnumSchema<LevelChangeAdmission>
{
    static constexpr std::array Values = {
        EnumValue{ LevelChangeAdmission::Accepted, "accepted", "Accepted", "" },
        EnumValue{ LevelChangeAdmission::Busy, "busy", "Busy", "another level change is under way" },
        EnumValue{ LevelChangeAdmission::NotCooked, "not_cooked", "Not cooked", "the level is not cooked" },
        EnumValue{ LevelChangeAdmission::NotAuthority, "not_authority", "Not the authority",
                   "this machine is not the authority" },
        EnumValue{ LevelChangeAdmission::InSession, "in_session", "In a session", "a network session is running" },
    };
};

// The admission's description from its schema.
[[nodiscard]] const char* LevelChangeAdmissionReason(LevelChangeAdmission admission);

// What a level change keeps of the level it enters.
enum class LevelMemory : std::uint8_t
{
    // As the game left it: what its zones remember applies.
    Remembered,
    // As content made it: its memory and the records waiting in it are forgotten first.
    Authored,
};

template<>
struct EnumSchema<LevelMemory>
{
    static constexpr std::array Values = {
        EnumValue{ LevelMemory::Remembered, "remembered", "Remembered" },
        EnumValue{ LevelMemory::Authored, "authored", "Authored" },
    };
};

enum class LevelChangeKind : std::uint8_t
{
    // The game goes on, in another level or this one again.
    Travel,
    // Every level's memory, every runtime held record and every unclaimed section goes.
    NewGame,
    // What every level remembers is replaced; bodies come from the save.
    Restore,
};

// Built only through its named constructors: docs/gameplay/game-module.md, "Changing level".
class LevelChangeRequest
{
public:
    [[nodiscard]] static LevelChangeRequest Travel(LevelReference level, LevelMemory memory);
    [[nodiscard]] static LevelChangeRequest NewGame(LevelReference level);
    [[nodiscard]] static LevelChangeRequest Restore(LevelReference level, std::vector<DurableLevelState> remembered);

    // A world's starting zone; the manifest's start zone when absent or unknown.
    LevelChangeRequest& Focused(ZoneId zone);

    [[nodiscard]] LevelChangeKind Kind() const { return Kind_; }
    [[nodiscard]] const LevelReference& Level() const { return Level_; }
    [[nodiscard]] LevelMemory Memory() const { return Memory_; }
    [[nodiscard]] const std::optional<ZoneId>& Focus() const { return Focus_; }
    [[nodiscard]] const std::vector<DurableLevelState>& Remembered() const { return Remembered_; }

private:
    LevelChangeRequest(LevelChangeKind kind, LevelReference level, LevelMemory memory);

    LevelChangeKind Kind_;
    LevelReference Level_;
    LevelMemory Memory_;
    std::optional<ZoneId> Focus_;
    std::vector<DurableLevelState> Remembered_;
};

// docs/gameplay/game-module.md, "Changing level". The first load, with nothing
// loaded, is admitted on any machine and in a session: it changes nothing a
// peer was told.
class LevelChange
{
public:
    explicit LevelChange(Engine& engine);

    [[nodiscard]] LevelChangeAdmission Request(LevelChangeRequest request);

    [[nodiscard]] LevelChangeStatus Status() const { return Current; }
    // What the level brings back may still be on its way.
    [[nodiscard]] bool UnderWay() const;
    // Counts accepted requests, so a caller can tell its own change from a later one.
    [[nodiscard]] std::uint64_t Serial() const { return Accepted; }
    // Of the latest accepted request.
    [[nodiscard]] LevelChangeKind Kind() const { return LatestKind; }
    [[nodiscard]] const std::vector<std::string>& Failure() const { return Reasons; }

    // At the zone-residency phase, before streaming: no frame view is live.
    void Commit();
    void Advance();

private:
    void Fail(std::vector<std::string> reasons);
    [[nodiscard]] static bool Forgets(const LevelChangeRequest& request, const std::optional<LevelReference>& leaving);
    static void ForgetFor(World& world, const LevelChangeRequest& request);
    static void RestateEnded(World& world, const LevelChangeRequest& request);
    [[nodiscard]] bool BodiesArrived(const World& world) const;

    Engine& Host;
    std::optional<LevelChangeRequest> Waiting;
    LevelChangeStatus Current = LevelChangeStatus::Idle;
    std::uint64_t Accepted = 0;
    LevelChangeKind LatestKind = LevelChangeKind::Travel;
    std::vector<EntityId> Released;
    std::vector<std::string> Reasons;
};
