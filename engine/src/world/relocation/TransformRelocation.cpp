#include <world/WorldComponentRegistration.h>

#include <world/GravityFrame.h>
#include <world/relocation/RelocationRules.h>
#include <world/transform/DerivedTransform.h>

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

    // Composed and not mapped: a body just stepped has moved since its world pose was propagated.
    // After the rule above, as the root's local pose is in world space.
    void FollowLocalPose(void*, World& world, EntityId entity, const RelocationFrame& frame)
    {
        WorldTransform& placed = *world.TryGet<WorldTransform>(entity);
        placed.Value = world.TryGet<LocalTransform>(entity) != nullptr ? ComposeWorldTransform(world, entity)
                                                                       : frame.MapPose(placed.Value);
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

    void CarryGravity(void*, World& world, EntityId entity, const RelocationFrame& frame)
    {
        if (!frame.GravityCarriedBy)
            return;
        const GravityFrame carried = CarriedGravityFrame(GravityFrameOf(world, entity), frame.Mapping.Rotation);
        (void)SetGravityFrame(world, entity, UnitRotationOf(carried), *frame.GravityCarriedBy);
    }
}

void RegisterWorldRelocation(World& world)
{
    SetRelocationRule<LocalTransform>(world, RelocationRuleKind::Maps, &MapRootPose);
    SetRelocationRule<WorldTransform>(world, RelocationRuleKind::Maps, &FollowLocalPose);
    SetRelocationRule<WorldTransformHistory>(world, RelocationRuleKind::Maps, &CarryHistory);
    SetRelocationRule<GravityFrame>(world, RelocationRuleKind::Maps, &CarryGravity);
}
