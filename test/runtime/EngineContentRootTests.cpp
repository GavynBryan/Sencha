#include "../support/CapturedLog.h"
#include "../support/ScopedEnv.h"

#include <assets/runtime/ContentMount.h>
#include <assets/runtime/ContentRoot.h>
#include <assets/runtime/EngineContentRoot.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetRegistry.h>
#include <core/logging/LoggingProvider.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <gtest/gtest.h>

TEST(EngineContentRoot, IsThePackageTheBuildPutBesideTheEngine)
{
    const ScopedEnv unset("SENCHA_ENGINE_CONTENT", nullptr);
    EXPECT_EQ(EngineContentRoot(), ShippedFolder() / "engine.spak");

    LoggingProvider logging;
    ComponentSerializerRegistry serializers;
    RuntimeAssets assets(logging, serializers);
    ASSERT_EQ(MountContentRoot(EngineContentRoot(), assets).Error, "");
    for (const char* shipped : { "asset://ui/pause.rml", "asset://materials/engine/water.smat",
                                 "asset://textures/engine/ripples.png", "asset://data/shell.bindings.sdata" })
        EXPECT_TRUE(assets.Registry.Contains(shipped)) << shipped;
}

// Named by hand, so a name that is wrong is said, never passed over for the one that ships.
TEST(EngineContentRoot, IsWhatTheEnvironmentNamesEvenWhenNothingIsThere)
{
    const ScopedEnv named("SENCHA_ENGINE_CONTENT", "/nowhere/engine.spak");
    EXPECT_EQ(EngineContentRoot(), std::filesystem::path("/nowhere/engine.spak"));

    LoggingProvider logging;
    CapturedLog& log = logging.AddSink<CapturedLog>();
    ComponentSerializerRegistry serializers;
    RuntimeAssets assets(logging, serializers);
    EXPECT_FALSE(MountContentRoot(EngineContentRoot(), assets).Error.empty());
    EXPECT_EQ(log.Count(LogLevel::Error, "/nowhere/engine.spak"), 1u);
}
