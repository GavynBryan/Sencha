#include "vocabulary/ProjectVocabulary.h"

#include <assets/runtime/RuntimeAssets.h>
#include <core/logging/LoggingProvider.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <gtest/gtest.h>

// The words content may use are declared once for every view, and again only when they may have changed.

TEST(ProjectVocabulary, IsDeclaredOnceUntilItIsForgotten)
{
    LoggingProvider logging;
    ComponentSerializerRegistry serializers;
    RuntimeAssets assets(logging, serializers);
    int declared = 0;
    ProjectVocabulary vocabulary(assets, [&](VocabularyCatalog&) { ++declared; });
    EXPECT_EQ(declared, 0) << "nobody asked yet";

    const std::uint64_t first = vocabulary.Revision();
    EXPECT_EQ(&vocabulary.Names(), &vocabulary.Names());
    EXPECT_EQ(declared, 1);
    EXPECT_EQ(vocabulary.Revision(), first);

    vocabulary.Forget();
    EXPECT_NE(vocabulary.Revision(), first) << "whoever kept something made of the words has to make it again";
    (void)vocabulary.Names();
    EXPECT_EQ(declared, 2);
}
