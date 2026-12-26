#pragma once

#include <core/metadata/EnumSchema.h>
#include <ecs/EntityId.h>
#include <gameplay_tags/GameplayTagId.h>
#include <math/Vec.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

class World;
struct DecisionProfile;

// The most allies one agent counts: the nearest, where its group has more.
inline constexpr std::size_t kMostDecisionAllies = 32;

// Allies of one kind decide by the same profile.
enum class AllyKind : std::uint8_t
{
    Any,
    Own,
    Other,
};

template <>
struct EnumSchema<AllyKind>
{
    static constexpr std::array Values = {
        EnumValue{ AllyKind::Any, "any", "Any", "Every ally." },
        EnumValue{ AllyKind::Own, "own", "Its own kind", "Allies with the same profile as the agent." },
        EnumValue{ AllyKind::Other, "other", "Another kind", "Allies with another profile." },
    };
};

enum class AllyView : std::uint8_t
{
    Any,
    Seen,
    Unseen,
};

template <>
struct EnumSchema<AllyView>
{
    static constexpr std::array Values = {
        EnumValue{ AllyView::Any, "any", "Seen or not", "Whether or not the target sees them." },
        EnumValue{ AllyView::Seen, "seen", "Seen by the target", "Those the target sees this tick." },
        EnumValue{ AllyView::Unseen, "unseen", "Unseen by the target", "Those the target does not see this tick." },
    };
};

// Another agent of the group that has known of a target, within the asker's ally radius.
struct DecisionAlly
{
    EntityId Entity;
    Vec3d At = Vec3d::Zero();
    // Where it is headed, or where it stands.
    Vec3d Place = Vec3d::Zero();
    // From where the asker knows its own target to be; infinite while it has never known of one.
    float TargetDistance = 0.0f;
    AllyKind Kind = AllyKind::Other;
    // By the asker's target, this tick.
    AllyView View = AllyView::Unseen;
    float SecondsSinceSeen = 0.0f;
};

struct AllyFilter
{
    AllyKind Kind = AllyKind::Any;
    AllyView View = AllyView::Any;
    // Metres from the target; zero is any distance.
    float TargetWithin = 0.0f;

    [[nodiscard]] bool Passes(const DecisionAlly& ally) const;
};

// Who shares a group with whom, as a World resource each decision pass writes afresh.
class DecisionAllies
{
public:
    struct Member
    {
        EntityId Entity;
        GameplayTagId Group;
        // Only compared, never read: it may be gone once the pass has ended.
        const DecisionProfile* Profile = nullptr;
        // Zero counts every member of the group.
        float AllyRadius = 0.0f;
        Vec3d At = Vec3d::Zero();
    };

    void BeginPass();
    // In the order of their entities.
    void Add(const Member& member);
    // Until the next decision begins or the pass ends, an asker's allies are gathered once.
    void BeginDecision() { Forget(); }
    void EndPass();

    // How many agents the last pass found in `group`, near or far.
    [[nodiscard]] std::uint32_t MembersOf(GameplayTagId group) const;
    // In the order of their entities; valid until the next question.
    [[nodiscard]] std::span<const DecisionAlly> Of(const World& world, EntityId agent) const;
    // Allies past kMostDecisionAllies that the pass's questions did not count.
    [[nodiscard]] std::size_t LeftOut() const { return LeftOutThisPass; }

private:
    void Gather(const World& world, EntityId agent) const;
    void Forget();

    std::vector<Member> Members;
    bool Deciding = false;
    mutable EntityId Asker;
    mutable std::vector<DecisionAlly> Gathered;
    mutable std::size_t LeftOutThisPass = 0;
};

// None before the first decision pass; valid until the next question.
[[nodiscard]] std::span<const DecisionAlly> AlliesOf(const World& world, EntityId agent);
// Since the agent or any ally saw its own target. Unavailable without a DecisionAgent.
[[nodiscard]] std::optional<float> SecondsSinceGroupSaw(const World& world, EntityId agent);
// The nearest to the asker's target of those that pass; null when none does.
[[nodiscard]] const DecisionAlly* AllyNearestTarget(std::span<const DecisionAlly> allies, const AllyFilter& filter);
