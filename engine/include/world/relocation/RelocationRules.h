#pragma once

#include <ecs/ComponentId.h>
#include <ecs/EntityId.h>
#include <ecs/World.h>
#include <math/geometry/3d/Transform3d.h>
#include <world/GravityFrameChanges.h>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// What a relocation does to a look and to a wish, which are measured in their owner's own gravity frame.
struct TurnsInFrame
{
    Quatf Aim = Quatf::Identity();
    // As the body turned.
    Quatf Body = Quatf::Identity();
};

struct RelocationFrame
{
    // What points and velocities go through.
    Transform3f Mapping = Transform3f::Identity();
    // What poses go through: Mapping unless the RigidRelocation gave a PoseMapping.
    Transform3f PoseMapping = Transform3f::Identity();
    Transform3f RootBefore = Transform3f::Identity();
    // The root's own up, before any rule turned its gravity frame.
    Vec3d RootUpBefore = Vec3d::Up();
    float TickFraction = 0.0f;
    // Set where each member's gravity goes through Mapping with it.
    std::optional<GravityFrameCause> GravityCarriedBy{};
    // Root first.
    std::span<const EntityId> Group;
    // Of each of Group, in its order, worked out before any rule turned a gravity frame.
    std::span<const TurnsInFrame> Turns{};

    [[nodiscard]] Vec3d MapPoint(const Vec3d& point) const { return Mapping.TransformPoint(point); }
    [[nodiscard]] Vec3d MapVector(const Vec3d& vector) const { return Mapping.Rotation.RotateVector(vector); }
    [[nodiscard]] Transform3f MapPose(const Transform3f& pose) const { return PoseMapping * pose; }
    [[nodiscard]] Vec3d MapPosePoint(const Vec3d& point) const { return PoseMapping.TransformPoint(point); }
    // For a direction that belongs to the body, not to the world: its up axis.
    [[nodiscard]] Vec3d MapPoseVector(const Vec3d& vector) const { return PoseMapping.Rotation.RotateVector(vector); }
    // Of a member of Group. Turns nothing for a placement.
    [[nodiscard]] TurnsInFrame TurnsOf(EntityId member) const;
};

enum class RelocationRuleKind : std::uint8_t
{
    Maps,
    // After every Maps rule: a backend's copy of state those rules relocated.
    Mirrors,
    Refuses,
};

using RelocateComponentFn = void (*)(void* context, World& world, EntityId entity, const RelocationFrame& frame);
using RelocateGroupFn = void (*)(void* context, World& world, std::span<const EntityId> group,
                                 const RelocationFrame& frame);

// A World resource (docs/gameplay/relocation.md). Rules run on the owner
// thread outside any query and may not change archetypes.
class RelocationRules
{
public:
    struct ComponentRule
    {
        ComponentId Component = InvalidComponentId;
        RelocationRuleKind Kind = RelocationRuleKind::Maps;
        RelocateComponentFn Relocate = nullptr;
        void* Context = nullptr;
    };

    struct GroupRule
    {
        RelocateGroupFn Relocate = nullptr;
        void* Context = nullptr;
    };

    // One rule per component: a second replaces the first.
    void Set(const ComponentRule& rule);
    // Once per relocation, after the Maps rules. Idempotent.
    void AddGroupRule(const GroupRule& rule);

    [[nodiscard]] std::span<const ComponentRule> ComponentRules() const { return Components; }
    [[nodiscard]] std::span<const GroupRule> GroupRules() const { return Groups; }

private:
    std::vector<ComponentRule> Components;
    std::vector<GroupRule> Groups;
};

RelocationRules& EnsureRelocationRules(World& world);

template <typename T>
void SetRelocationRule(World& world, RelocationRuleKind kind, RelocateComponentFn relocate, void* context = nullptr)
{
    if (!world.IsRegistered<T>())
        return;
    EnsureRelocationRules(world).Set(RelocationRules::ComponentRule{
        .Component = world.GetComponentId<T>(), .Kind = kind, .Relocate = relocate, .Context = context });
}

template <typename T>
void RefuseRelocation(World& world)
{
    SetRelocationRule<T>(world, RelocationRuleKind::Refuses, nullptr);
}

template <typename T, void (*Relocate)(T&, const RelocationFrame&)>
void RelocateValue(void*, World& world, EntityId entity, const RelocationFrame& frame)
{
    if (T* value = world.TryGet<T>(entity))
        Relocate(*value, frame);
}
