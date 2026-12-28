#include "data/DataDocumentStore.h"
#include "documents/DocumentSourceSet.h"

#include <assets/runtime/ContentMount.h>
#include <assets/runtime/EngineContentRoot.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/logging/LoggingProvider.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <gtest/gtest.h>

// A project can use a data asset from a package, and has no file of it to change.
TEST(PackagedDataDocument, IsNotOpenedToEdit)
{
    LoggingProvider logging;
    ComponentSerializerRegistry serializers;
    RuntimeAssets assets(logging, serializers);
    ASSERT_EQ(MountContentRoot(EngineContentRoot(), assets).Error, "");
    DocumentSourceSet sources;
    DataDocumentStore store(assets, sources);

    std::string error;
    EXPECT_EQ(store.Open("asset://animation/engine.facts.sdata", error), nullptr);
    EXPECT_NE(error.find("in a package"), std::string::npos) << error;
}
