// Components that say something by being there, given by a scene and by no code.

#include <core/json/JsonParser.h>
#include <core/json/JsonStringify.h>
#include <navigation/NavigationGeometry.h>
#include <net/NetReplicationComponents.h>
#include <world/ComponentRegistrar.h>
#include <world/RuntimeComponentSchema.h>
#include <world/registry/Registry.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/serialization/SceneSerializer.h>

#include <gtest/gtest.h>

#include <string>
#include <string_view>

namespace
{
template <typename Marker>
void ExpectAuthored(std::string_view key)
{
    ComponentSerializerRegistry serializers;
    RegisterEngineSceneSerializers(serializers);
    const auto registry = [] {
        Registry made;
        ComponentRegistrar components(made.Components);
        RegisterEngineComponents(components);
        return made;
    };
    Registry source = registry();
    source.Components.AddComponent(source.Components.CreateEntity(), Marker{});
    (void)source.Components.CreateEntity();

    const std::string written = JsonStringify(SaveSceneJson(source, serializers), true);
    EXPECT_NE(written.find("\"" + std::string(key) + "\""), std::string::npos) << written;
    const auto parsed = JsonParse(written);
    ASSERT_TRUE(parsed.has_value());
    Registry loaded = registry();
    ASSERT_TRUE(LoadSceneJson(*parsed, loaded, serializers));

    int marked = 0;
    loaded.Components.ForEachComponent<Marker>([&](EntityId, const Marker&) { ++marked; });
    EXPECT_EQ(marked, 1);
}
} // namespace

TEST(AuthoredMarkers, ASceneSaysWhatChangesWhereAgentsWalk) { ExpectAuthored<NavigationGeometry>("Nav Geometry"); }

TEST(AuthoredMarkers, ASceneSaysWhatEveryMachineIsToldOf) { ExpectAuthored<NetReplicated>("Replicated"); }
