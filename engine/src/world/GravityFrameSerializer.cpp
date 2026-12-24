#include <world/GravityFrameSerializer.h>

#include <world/GravityFrame.h>
#include <world/serialization/ComponentSerializer.h>

#include <optional>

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
            GravityFrame& loaded = *world.TryGet<GravityFrame>(entity);
            const std::optional<Quatf> canonical = CanonicalGravityFrame(loaded.Rotation);
            loaded.Rotation = canonical.value_or(Quatf::Identity());
            if (!canonical)
                archive.MarkInvalidField("rotation");
            return canonical.has_value();
        }
    };
}

std::unique_ptr<IComponentSerializer> MakeGravityFrameSerializer()
{
    return std::make_unique<GravityFrameSerializer>();
}
