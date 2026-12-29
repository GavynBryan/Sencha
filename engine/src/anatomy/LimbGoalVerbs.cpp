#include <anatomy/LimbGoalVerbs.h>

#include <anatomy/AnatomyBinding.h>
#include <anim/AnimRig.h>
#include <anim/AnimRigBinding.h>
#include <anim/AnimRigComposition.h>
#include <anim/LimbGoals.h>
#include <core/hash/Fnv1a.h>
#include <ecs/Query.h>
#include <ecs/World.h>

#include <algorithm>

struct LimbGoalOperations::Asked
{
    EntityId Who{};
    LimbGoalKind Kind = LimbGoalKind::Look;
    std::string_view Limb{}; // empty for every one that does this
    std::optional<EntityId> Target{};
    std::optional<Vec3d> Point{};
    std::string_view Socket{}; // empty for none
};

namespace
{
const AnimBoundRig* RigOf(World& world, EntityId entity)
{
    const AnimRig* rig = std::as_const(world).TryGetIfRegistered<AnimRig>(entity);
    AnimRigBindings* bindings = world.TryGetResource<AnimRigBindings>();
    return rig != nullptr && bindings != nullptr ? bindings->Resolve(rig->Rig, world) : nullptr;
}

std::uint32_t KeyOr(std::string_view name, std::uint32_t none)
{
    return name.empty() ? none : NameWireKey(name);
}

AnatomyLimbUse UseFor(LimbGoalKind kind)
{
    return kind == LimbGoalKind::Look ? AnatomyLimbUse::Looks : AnatomyLimbUse::Reaches;
}

// What is still loading cannot be asked about its limbs, so only what is known to be missing is refused.
bool LacksLimb(World& world, EntityId who, AnatomyLimbUse use, std::string_view name)
{
    const AnimBoundRig* rig = RigOf(world, who);
    if (rig == nullptr || !rig->Valid)
        return false;
    if (!rig->Anatomy.IsValid())
        return true;
    AnatomyBindings* anatomies = world.TryGetResource<AnatomyBindings>();
    const AnatomyBinding* anatomy =
        anatomies != nullptr ? anatomies->Resolve(rig->Anatomy, rig->Skeleton, world) : nullptr;
    return anatomy != nullptr && std::ranges::none_of(anatomy->Limbs, [&](const AnatomyBoundLimb& limb) {
        return limb.Does == use && (name.empty() || limb.Name == name);
    });
}

bool LacksSocket(World& world, EntityId target, std::string_view socket)
{
    if (std::as_const(world).TryGetIfRegistered<AnimRig>(target) == nullptr)
        return true;
    const AnimBoundRig* rig = RigOf(world, target);
    return rig != nullptr && rig->Valid && !rig->FindSocket(socket).IsValid();
}
} // namespace

LimbGoalRefusal LimbGoalOperations::WhyNot(const Asked& asked) const
{
    const World& reader = *Entities;
    if (!reader.IsAlive(asked.Who) || reader.TryGetIfRegistered<AnimRig>(asked.Who) == nullptr
        || !reader.IsRegistered<LimbGoals>())
        return LimbGoalRefusal::NoRig;
    if (asked.Target.has_value() == asked.Point.has_value() || (asked.Target && !reader.IsAlive(*asked.Target)))
        return LimbGoalRefusal::NoPlace;
    if (LacksLimb(*Entities, asked.Who, UseFor(asked.Kind), asked.Limb))
        return LimbGoalRefusal::NoLimb;
    if (!asked.Socket.empty() && (!asked.Target || LacksSocket(*Entities, *asked.Target, asked.Socket)))
        return LimbGoalRefusal::NoSocket;
    return LimbGoalRefusal::None;
}

VerbRefusal<LimbGoalRefusal> LimbGoalOperations::Hold(const VerbInvocation& invocation, const Asked& asked)
{
    if (const LimbGoalRefusal refused = WhyNot(asked); refused != LimbGoalRefusal::None)
        return refused;
    const LimbGoal goal{ .Owner = invocation.Owner, .Target = asked.Target.value_or(EntityId{}),
                         .Point = asked.Point.value_or(Vec3d::Zero()), .Limb = KeyOr(asked.Limb, kEveryLimb),
                         .Socket = KeyOr(asked.Socket, kNoSocket), .Kind = asked.Kind, .AtTarget = asked.Target.has_value() };
    if (!Entities->HasComponent<LimbGoals>(asked.Who))
        Entities->AddComponent<LimbGoals>(asked.Who, LimbGoals{});
    LimbGoals& held = *Entities->TryGet<LimbGoals>(asked.Who);
    const bool moves = invocation.Step == LeaseStep::Update;
    if (!(moves ? MoveLimbGoal(held, goal) : HoldLimbGoal(held, goal)))
        return moves ? LimbGoalRefusal::NotHeld : LimbGoalRefusal::NoRoom;
    // A rig is posed for the simulation only when something there asks: here, the one reaching for its socket.
    if (!asked.Socket.empty() && !Entities->HasComponent<AnimSimulatedPoseConsumer>(*asked.Target))
        Entities->AddComponent<AnimSimulatedPoseConsumer>(*asked.Target, AnimSimulatedPoseConsumer{});
    return LimbGoalRefusal::None;
}

void LimbGoalOperations::LetGo(const VerbInvocation& invocation, LimbGoalKind kind)
{
    if (!Entities->IsRegistered<LimbGoals>())
        return;
    Query<Write<LimbGoals>> held(*Entities);
    held.ForEachChunk([&](auto& view) {
        for (LimbGoals& goals : view.template Write<LimbGoals>())
            LetGoOfLimbGoal(goals, invocation.Owner, kind);
    });
}

VerbRefusal<LimbGoalRefusal> LimbGoalOperations::Look(const VerbInvocation& invocation, EntityId who,
                                                      std::optional<EntityId> target, std::optional<Vec3d> point,
                                                      std::optional<std::string_view> limb,
                                                      std::optional<std::string_view> socket)
{
    return Hold(invocation, { .Who = who, .Kind = LimbGoalKind::Look, .Limb = limb.value_or(""), .Target = target,
                              .Point = point, .Socket = socket.value_or("") });
}

VerbAdmission LimbGoalOperations::EndLook(const VerbInvocation& invocation)
{
    LetGo(invocation, LimbGoalKind::Look);
    return VerbAdmission::Accepted;
}

VerbRefusal<LimbGoalRefusal> LimbGoalOperations::Reach(const VerbInvocation& invocation, EntityId who,
                                                       std::string_view limb, std::optional<EntityId> target,
                                                       std::optional<std::string_view> socket, std::optional<Vec3d> point)
{
    if (limb.empty())
        return LimbGoalRefusal::NoLimb;
    return Hold(invocation, { .Who = who, .Kind = LimbGoalKind::Reach, .Limb = limb, .Target = target, .Point = point,
                              .Socket = socket.value_or("") });
}

VerbAdmission LimbGoalOperations::EndReach(const VerbInvocation& invocation)
{
    LetGo(invocation, LimbGoalKind::Reach);
    return VerbAdmission::Accepted;
}
