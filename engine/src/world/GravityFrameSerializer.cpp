#include <world/GravityFrameSerializer.h>

#include <world/GravityFrame.h>
#include <world/serialization/ComponentSerializer.h>

namespace
{
    class GravityFrameSerializer final : public ComponentSerializer<GravityFrame>
    {
    public:
        bool LoadIntoWorld(IReadArchive& archive, EntityId entity, World& world,
                           SceneSerializationContext& context) override
        {
            if (!ComponentSerializer<GravityFrame>::LoadIntoWorld(archive, entity, world, context))
                return false;
            if (SetGravityFrame(world, entity, world.TryGet<GravityFrame>(entity)->Rotation))
                return true;
            *world.TryGet<GravityFrame>(entity) = {};
            archive.MarkInvalidField("rotation");
            return false;
        }
    };
}

std::unique_ptr<IComponentSerializer> MakeGravityFrameSerializer()
{
    return std::make_unique<GravityFrameSerializer>();
}
