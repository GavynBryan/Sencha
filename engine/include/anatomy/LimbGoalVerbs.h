#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <authored/VerbInvocation.h>
#include <authored/VerbResult.h>
#include <core/metadata/EnumSchema.h>
#include <ecs/EntityId.h>
#include <math/Vec.h>

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

class World;
enum class LimbGoalKind : std::uint8_t;

enum class LimbGoalRefusal : std::uint8_t
{
    None,
    NoRig,
    NoPlace,
    NoLimb,
    NoSocket,
    NoRoom,
    NotHeld,
};

template <>
struct EnumSchema<LimbGoalRefusal>
{
    static constexpr std::array Values = {
        EnumValue{ LimbGoalRefusal::None, "none" },
        EnumValue{ LimbGoalRefusal::NoRig, "no_rig", "No rig", "It is not animated." },
        EnumValue{ LimbGoalRefusal::NoPlace, "no_place", "No place", "It names a target or a point, and one of them." },
        EnumValue{ LimbGoalRefusal::NoLimb, "no_limb", "No limb", "Its anatomy has no such limb that does this." },
        EnumValue{ LimbGoalRefusal::NoSocket, "no_socket", "No socket", "The target's rig has no such socket." },
        EnumValue{ LimbGoalRefusal::NoRoom, "no_room", "No room", "As many goals are held for it as can be." },
        EnumValue{ LimbGoalRefusal::NotHeld, "not_held", "Not held", "Whoever would move the goal holds none." },
    };
};

// Goals for the limbs an anatomy names (docs/gameplay/anatomy.md, "Limbs").
class LimbGoalOperations
{
public:
    explicit LimbGoalOperations(World& world) : Entities(&world) {}

    SENCHA_LEASE("anim.look")
    SENCHA_LABEL("Look at")
    SENCHA_PHRASE("Keep {who} looking at [{target}][{point}]")
    SENCHA_CATEGORY("Animation")
    SENCHA_REFUSES("no_rig,no_place,no_limb,no_socket,no_room,not_held")
    SENCHA_DESCRIPTION("Turns a character's head, or whatever its anatomy says looks, toward a target or a point while "
                       "held. The latest to ask has it.")
    SENCHA_PREDICTION(Simulation)
    SENCHA_UPDATES
    VerbRefusal<LimbGoalRefusal> Look(
        const VerbInvocation& invocation,
        SENCHA_TARGET("who") SENCHA_LABEL("Who") SENCHA_DESCRIPTION("The animated entity.") EntityId who,
        SENCHA_ARG("target") SENCHA_LABEL("Target")
            SENCHA_DESCRIPTION("What it looks at, where that aims from. It lets go once that has gone.")
                std::optional<EntityId> target = std::nullopt,
        SENCHA_ARG("point") SENCHA_LABEL("Point") SENCHA_DESCRIPTION("Where it looks, in place of a target.")
            std::optional<Vec3d> point = std::nullopt,
        SENCHA_ARG("limb") SENCHA_LABEL("Limb")
            SENCHA_DESCRIPTION("Which of its limbs that look; all of them when absent or empty.")
                std::optional<std::string_view> limb = std::nullopt,
        SENCHA_ARG("socket") SENCHA_LABEL("Socket") SENCHA_DESCRIPTION("A rig socket of the target to look at.")
            std::optional<std::string_view> socket = std::nullopt);
    SENCHA_LEASE_RELEASE("anim.look")
    VerbAdmission EndLook(const VerbInvocation& invocation);

    SENCHA_LEASE("anim.reach")
    SENCHA_LABEL("Reach for")
    SENCHA_PHRASE("Keep {who}'s {limb} on [{target}][{point}]")
    SENCHA_CATEGORY("Animation")
    SENCHA_REFUSES("no_rig,no_place,no_limb,no_socket,no_room,not_held")
    SENCHA_DESCRIPTION("Brings a character's hand, or another limb its anatomy says reaches, to a target or a point while "
                       "held. The latest to ask has it.")
    SENCHA_PREDICTION(Simulation)
    SENCHA_UPDATES
    VerbRefusal<LimbGoalRefusal> Reach(
        const VerbInvocation& invocation,
        SENCHA_TARGET("who") SENCHA_LABEL("Who") SENCHA_DESCRIPTION("The animated entity.") EntityId who,
        SENCHA_ARG("limb") SENCHA_LABEL("Limb") SENCHA_DESCRIPTION("Which limb, as its anatomy names it.")
            std::string_view limb,
        SENCHA_ARG("target") SENCHA_LABEL("Target")
            SENCHA_DESCRIPTION("What it reaches for. It lets go once that has gone.")
                std::optional<EntityId> target = std::nullopt,
        SENCHA_ARG("socket") SENCHA_LABEL("Socket")
            SENCHA_DESCRIPTION("A rig socket of the target; the target's origin when absent or empty.")
                std::optional<std::string_view> socket = std::nullopt,
        SENCHA_ARG("point") SENCHA_LABEL("Point") SENCHA_DESCRIPTION("Where it reaches, in place of a target.")
            std::optional<Vec3d> point = std::nullopt);
    SENCHA_LEASE_RELEASE("anim.reach")
    VerbAdmission EndReach(const VerbInvocation& invocation);

    [[nodiscard]] const World& AuthoredWorld() const { return *Entities; }

private:
    struct Asked;

    VerbRefusal<LimbGoalRefusal> Hold(const VerbInvocation& invocation, const Asked& asked);
    [[nodiscard]] LimbGoalRefusal WhyNot(const Asked& asked) const;
    void LetGo(const VerbInvocation& invocation, LimbGoalKind kind);

    World* Entities;
};

#if !defined(SENCHA_CODEGEN)
#  include <anatomy/LimbGoalVerbs.sencha.h>
#endif
