#pragma once

#include <ecs/EntityId.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagId.h>
#include <movement/LocomotionStep.h>
#include <movement/components/CharacterMovement.h>

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

class GameplayTagRegistry;

// The mode of a character that something else places, such as its seat.
inline constexpr std::string_view kSeatedMode = "movement.mode.seated";

struct LocomotionModeEntry
{
    LocomotionModeId Id{};
    std::string Name{};
    GameplayTagId ActiveTag{};
    GameplayTagId RequestTag{};

    // How a character in the mode moves: live, replayed, or in time of its own.
    LocomotionStepFn Step = nullptr;

    // CanEnter is evaluated before the current session is touched. EnterSession
    // may therefore assume its required candidate data exists. This is the seam
    // that lets a mode such as Cling capture a surface before requesting entry,
    // then atomically turn that candidate into the live session.
    std::function<bool(const World&, EntityId)> CanEnter{};
    std::function<void(World&, EntityId)> EnterSession{};
    std::function<void(World&, EntityId)> ExitSession{};
    std::function<void(World&, EntityId)> DiscardCandidate{};

    [[nodiscard]] bool HasSession() const
    {
        return static_cast<bool>(EnterSession) && static_cast<bool>(ExitSession);
    }
};

//=============================================================================
// LocomotionModeRegistry
//
// The open set of locomotion modes. A mode is a registration, not a type: an
// id, a name, its active and request tags, and optionally the session
// component it owns. A game module adds a mode without editing any engine
// system, which is why nothing here switches on a fixed set.
//
// Ids are registration order starting at 1, so they are stable within a run
// and meaningless across runs. Modes are never unregistered.
//=============================================================================
class LocomotionModeRegistry
{
public:
    explicit LocomotionModeRegistry(GameplayTagRegistry& tags);

    [[nodiscard]] LocomotionModeId RegisterFree(std::string name = "movement.mode.free");

    [[nodiscard]] LocomotionModeId RegisterSwim(std::string name = "movement.mode.swim");

    // A mode that keeps nothing of its own between ticks.
    [[nodiscard]] LocomotionModeId Register(std::string name, LocomotionStepFn step);

    template<typename Session>
    [[nodiscard]] LocomotionModeId Register(std::string name, LocomotionStepFn step)
    {
        static_assert(std::is_trivially_copyable_v<Session>);
        return Add(LocomotionModeEntry{
            .Name = std::move(name),
            .Step = step,
            .EnterSession = [](World& world, EntityId entity) { AddMissing(world, entity, Session{}); },
            .ExitSession = &RemovePresent<Session>,
        });
    }

    template<typename Session, typename Candidate, typename Convert>
    [[nodiscard]] LocomotionModeId RegisterWithCandidate(std::string name, Convert convert, LocomotionStepFn step)
    {
        static_assert(std::is_trivially_copyable_v<Session>);
        static_assert(std::is_trivially_copyable_v<Candidate>);

        return Add(LocomotionModeEntry{
            .Name = std::move(name),
            .Step = step,
            .CanEnter = [](const World& world, EntityId entity)
            {
                return world.TryGet<Candidate>(entity) != nullptr;
            },
            .EnterSession = [convert = std::move(convert)](World& world, EntityId entity)
            {
                const Candidate* candidate = std::as_const(world).TryGet<Candidate>(entity);
                if (candidate == nullptr)
                    return;
                const Session session = convert(*candidate);
                AddMissing(world, entity, session);
                world.RemoveComponent<Candidate>(entity);
            },
            .ExitSession = &RemovePresent<Session>,
            .DiscardCandidate = &RemovePresent<Candidate>,
        });
    }

    [[nodiscard]] const LocomotionModeEntry* Find(LocomotionModeId id) const;
    [[nodiscard]] const LocomotionModeEntry* Find(std::string_view name) const;
    [[nodiscard]] const LocomotionModeEntry* FindByRequestTag(GameplayTagId tag) const;
    // Null for a mode nothing here registered.
    [[nodiscard]] LocomotionStepFn StepOf(LocomotionModeId id) const
    {
        const LocomotionModeEntry* mode = Find(id);
        return mode != nullptr ? mode->Step : nullptr;
    }
    [[nodiscard]] std::span<const LocomotionModeEntry> Entries() const { return Modes; }
    [[nodiscard]] LocomotionModeId FreeMode() const { return Free; }
    [[nodiscard]] LocomotionModeId SwimMode() const { return Swim; }
    [[nodiscard]] uint64_t Generation() const { return RegistryGeneration; }

private:
    template<typename T>
    static void AddMissing(World& world, EntityId entity, const T& value)
    {
        if (!world.HasComponent<T>(entity))
            world.AddComponent<T>(entity, value);
    }

    template<typename T>
    static void RemovePresent(World& world, EntityId entity)
    {
        if (world.HasComponent<T>(entity))
            world.RemoveComponent<T>(entity);
    }

    // The entry's id and tags are the registry's to fill in.
    [[nodiscard]] LocomotionModeId Add(LocomotionModeEntry entry);

    GameplayTagRegistry& Tags;
    std::vector<LocomotionModeEntry> Modes;
    LocomotionModeId Free;
    LocomotionModeId Swim;
    uint64_t RegistryGeneration = 0;
};

[[nodiscard]] bool RequestLocomotionMode(World& world,
                                         EntityId entity,
                                         LocomotionModeId target,
                                         ModeRequestClass requestClass);
