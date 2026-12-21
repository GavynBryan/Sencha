// A tool that resolves content as the runtime does mounts the engine's own root
// under the project's, so the engine fact schema a rig extends resolves there too.

#include "ScopedEnv.h"
#include "project/Project.h"
#include "project/ProjectContentMount.h"

#include <assets/runtime/EngineContentRoot.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetRegistry.h>
#include <core/logging/LoggingProvider.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <gtest/gtest.h>

#include <filesystem>

TEST(EngineContentMount, TheEngineFactSchemaResolvesInAnEditorsStack)
{
    // A copy of the engine's fact schema in a root of its own, named by the
    // override, so the mount's import pass never writes into the source tree.
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "sencha_engine_content_mount";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root / "animation");
    std::filesystem::copy_file(std::filesystem::path(SENCHA_REPO_ROOT) / "engine/assets/animation/engine.facts.sdata",
                               root / "animation/engine.facts.sdata");
    const ScopedEnv engineRoot("SENCHA_ENGINE_CONTENT", root.string().c_str());
    EXPECT_EQ(EngineContentRoot(), root);

    {
        LoggingProvider logging;
        ComponentSerializerRegistry serializers;
        RuntimeAssets assets(logging, serializers);
        EXPECT_FALSE(assets.Registry.Contains("asset://animation/engine.facts.sdata"));
        EXPECT_TRUE(MountEngineAndProjectContent(ProjectDescriptor{}, assets, logging));
        EXPECT_TRUE(assets.Registry.Contains("asset://animation/engine.facts.sdata"));
        EXPECT_TRUE(assets.Assets.LoadLease("asset://animation/engine.facts.sdata", AssetType::Data));
    }

    std::filesystem::remove_all(root);
}

TEST(EngineContentMount, AProjectsFileIsReadOverTheEnginesAtTheSamePath)
{
    const std::filesystem::path base = std::filesystem::temp_directory_path() / "sencha_project_over_engine_mount";
    std::filesystem::remove_all(base);
    for (const char* root : { "engine", "project" })
    {
        std::filesystem::create_directories(base / root / "animation");
        std::filesystem::copy_file(std::filesystem::path(SENCHA_REPO_ROOT) / "engine/assets/animation/engine.facts.sdata",
                                   base / root / "animation/engine.facts.sdata");
    }
    const ScopedEnv engineRoot("SENCHA_ENGINE_CONTENT", (base / "engine").string().c_str());

    {
        LoggingProvider logging;
        ComponentSerializerRegistry serializers;
        RuntimeAssets assets(logging, serializers);
        ProjectDescriptor project;
        project.ContentRoots = { (base / "project").string() };
        EXPECT_TRUE(MountEngineAndProjectContent(project, assets, logging));

        const auto holders = assets.Registry.HoldersOf("asset://animation/engine.facts.sdata");
        ASSERT_EQ(holders.size(), 2u);
        EXPECT_EQ(holders[0]->Mount, assets.Registry.MountHolding(base / "project/animation"));
        EXPECT_EQ(holders[1]->Mount, assets.Registry.MountHolding(base / "engine/animation"));
    }

    std::filesystem::remove_all(base);
}
