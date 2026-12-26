// A prefab says what changes where agents walk, by the component being there.

#include <core/json/JsonParser.h>
#include <core/json/JsonStringify.h>
#include <ecs/Query.h>
#include <navigation/NavigationGeometry.h>
#include <world/ComponentRegistrar.h>
#include <world/RuntimeComponentSchema.h>
#include <world/registry/Registry.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/serialization/SceneSerializer.h>

#include <gtest/gtest.h>

#include <string>

namespace
{
Registry EngineRegistry()
{
    Registry made;
    ComponentRegistrar components(made.Components);
    RegisterEngineComponents(components);
    return made;
}
} // namespace

TEST(NavigationGeometryAuthoring, ASceneKeepsWhichEntityCarriesIt)
{
    ComponentSerializerRegistry serializers;
    RegisterEngineSceneSerializers(serializers);
    Registry source = EngineRegistry();
    source.Components.AddComponent(source.Components.CreateEntity(), NavigationGeometry{});
    (void)source.Components.CreateEntity();

    const std::string written = JsonStringify(SaveSceneJson(source, serializers), true);
    EXPECT_NE(written.find("\"Nav Geometry\""), std::string::npos) << written;
    const auto parsed = JsonParse(written);
    ASSERT_TRUE(parsed.has_value());
    Registry loaded = EngineRegistry();
    ASSERT_TRUE(LoadSceneJson(*parsed, loaded, serializers));

    Query<With<NavigationGeometry>> marked(loaded.Components);
    std::size_t count = 0;
    marked.ForEachChunk([&](auto& chunk) { count += chunk.Count(); });
    EXPECT_EQ(count, 1u);
}
