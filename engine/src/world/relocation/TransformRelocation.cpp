#include <world/WorldComponentRegistration.h>

#include <world/relocation/RelocationRules.h>

namespace
{
    // A child's local transform is in its parent's space.
    void MapRootPose(void*, World& world, EntityId entity, const RelocationFrame& frame)
    {
        if (world.HasComponent<Parent>(entity))
            return;
        if (LocalTransform* local = world.TryGet<LocalTransform>(entity))
            local->Value = frame.MapPose(local->Value);
    }

    void MapWorldPose(WorldTransform& placed, const RelocationFrame& frame)
    {
        placed.Value = frame.MapPose(placed.Value);
    }

    // The root leaves the link along it. A descendant keeps its place about the root, which
    // no longer lies along the link when the two mappings differ.
    void CarryHistory(void*, World& world, EntityId entity, const RelocationFrame& frame)
    {
        WorldTransformHistory* history = world.TryGet<WorldTransformHistory>(entity);
        if (history == nullptr)
            return;
        const Vec3d& centre = frame.RootBefore.Position;
        PoseCarry carry{ .Mapping = frame.Mapping,
                         .Turn = frame.PoseMapping.Rotation,
                         .Shift = frame.PoseMapping.TransformPoint(centre) - frame.Mapping.TransformPoint(centre) };
        if (entity != frame.Group.front())
        {
            carry.Mapping = frame.PoseMapping;
            carry.Mapping.Position = carry.Mapping.Position - carry.Shift;
        }
        CarryWorldTransformHistory(*history, carry, frame.TickFraction);
    }
}

void RegisterWorldRelocation(World& world)
{
    SetRelocationRule<LocalTransform>(world, RelocationRuleKind::Maps, &MapRootPose);
    SetRelocationRule<WorldTransform>(world, RelocationRuleKind::Maps,
                                      &RelocateValue<WorldTransform, &MapWorldPose>);
    SetRelocationRule<WorldTransformHistory>(world, RelocationRuleKind::Maps, &CarryHistory);
}
