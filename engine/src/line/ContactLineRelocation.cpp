#include <line/ContactLineRegistration.h>

#include <line/ContactLineSystem.h>
#include <world/GravityFrame.h>
#include <world/relocation/RelocationRules.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>

#include <algorithm>

namespace
{
    // A line out from a member that stays behind is carried with its instigator,
    // so its span never stretches across the mapping while it draws home.
    void CarryTipsOutFrom(World& world, std::span<const EntityId> group, const RelocationFrame& frame)
    {
        const auto among = [&](EntityId entity) { return std::ranges::find(group, entity) != group.end(); };
        world.ForEachComponent<ContactLineState>([&](EntityId line, ContactLineState& state) {
            if (among(line) || !among(state.Instigator))
                return;
            state.Tip = frame.MapPoint(state.Tip);
            if (LocalTransform* local = world.TryGet<LocalTransform>(line); local != nullptr && !world.HasComponent<Parent>(line))
                local->Value = frame.Mapping * local->Value;
            if (WorldTransform* placed = world.TryGet<WorldTransform>(line))
                placed->Value = frame.Mapping * placed->Value;
            if (WorldTransformHistory* history = world.TryGet<WorldTransformHistory>(line))
                CarryWorldTransformHistory(*history,
                                           PoseCarry{ .Mapping = frame.Mapping,
                                                      .Turn = frame.Mapping.Rotation,
                                                      .RootUpBefore = UpOf(world, line) },
                                           frame.TickFraction);
        });
    }

    void DrawLinesHome(void*, World& world, std::span<const EntityId> group, const RelocationFrame& frame)
    {
        CarryTipsOutFrom(world, group, frame);
        RetractContactLinesOf(world, group);
    }
}

void RegisterContactLineRelocation(World& world)
{
    if (world.IsRegistered<ContactLineState>())
        EnsureRelocationRules(world).AddGroupRule(RelocationRules::GroupRule{ .Relocate = &DrawLinesHome });
}
