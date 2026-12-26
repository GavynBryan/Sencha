// What an asset can do without is told of when it does not load, and nothing else is lost (docs/assets/pipeline.md).

#include <anim/AnimRigBinding.h>
#include <anim/SkeletonCache.h>
#include <assets/cook/AssetImporter.h>
#include <assets/hotreload/AssetHotReloader.h>
#include <assets/runtime/AssetPreloader.h>
#include <assets/runtime/RuntimeAssets.h>
#include <assets/skeleton/SkeletonSerializer.h>
#include <core/assets/AssetContent.h>
#include <core/assets/AssetRegistry.h>
#include <ecs/World.h>
#include <jobs/AsyncTaskQueue.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace
{
constexpr std::string_view kRig = "asset://figure/figure.rig.sdata";
constexpr std::string_view kAnatomy = "asset://figure/figure.anatomy.sdata";
constexpr std::string_view kSkeleton = "asset://figure/figure.sskel";
constexpr std::string_view kSlots = "asset://figure/figure.slots.sdata";

std::string RigWith(std::string_view more = {})
{
    return std::string(R"({ "type": "animation.rig", "version": 1, "data": {
        "anatomy": "asset://figure/figure.anatomy.sdata",)")
         + std::string(more) + R"("layers": [ { "name": "anim.layer.base" } ] } })";
}

std::string AnatomyWithShape(std::string_view shape)
{
    return std::string(R"({ "type": "anatomy", "version": 1, "data": { "skeleton": "asset://figure/figure.sskel",
        "parts": [ { "name": "chest", "bone": "chest", "shapes": [ { "type": ")")
         + std::string(shape) + R"(", "radius": 0.2, "half_height": 0.1 } ] } ] } })";
}

class HeldContent final : public IAssetContent
{
public:
    explicit HeldContent(std::vector<std::byte> bytes)
        : Bytes(std::move(bytes))
    {
    }
    explicit HeldContent(std::string_view text) { Write(text); }

    [[nodiscard]] bool Read(std::vector<std::byte>& out, std::string&) const override
    {
        out = Bytes;
        return true;
    }

    void Write(std::string_view text)
    {
        const auto bytes = std::as_bytes(std::span(text));
        Bytes.assign(bytes.begin(), bytes.end());
    }

private:
    std::vector<std::byte> Bytes;
};

struct Assets
{
    LoggingProvider Logging;
    ComponentSerializerRegistry Serializers;
    RuntimeAssets Held{ Logging, Serializers };
    AsyncTaskQueue Tasks{ 0 };
    AssetPreloader Preloader{ Logging, Held.Registry, Held.Assets, Tasks };

    Assets()
    {
        SkeletonData skeleton;
        skeleton.Joints.push_back({});
        skeleton.Joints.back().Name = "chest";
        std::vector<std::byte> bytes;
        EXPECT_TRUE(WriteSskelToBytes(skeleton, bytes));
        Add(kSkeleton, std::make_shared<HeldContent>(std::move(bytes)), AssetType::Skeleton);
    }

    std::shared_ptr<HeldContent> Add(std::string_view path, std::shared_ptr<HeldContent> content,
                                     AssetType type = AssetType::Data)
    {
        EXPECT_TRUE(Held.Registry.Register(AssetRecord{
            .Type = type, .SourceKind = AssetSourceKind::File, .Path = std::string(path), .Content = content }));
        return content;
    }

    std::shared_ptr<HeldContent> Add(std::string_view path, std::string_view text)
    {
        return Add(path, std::make_shared<HeldContent>(text));
    }

    void Work()
    {
        for (int round = 0; round < 8; ++round)
        {
            (void)Tasks.PumpWork();
            (void)Tasks.DrainCompletions();
        }
    }

    AssetLease Load(std::string_view path, bool ahead)
    {
        if (!ahead)
            return Held.Assets.LoadLease(path, AssetType::Data);
        const auto preload = Preloader.Begin(std::vector{ std::string(path) });
        Work();
        EXPECT_TRUE(preload->IsComplete());
        return Held.Assets.TryAcquireLease(path, AssetType::Data);
    }

    // As the file watcher says it.
    void Changed(std::string_view sourceRelPath)
    {
        const AssetImporterRegistry importers;
        AssetHotReloader(Logging, Held.Assets, Held.Registry, importers, Tasks, {}).ReloadSource(sourceRelPath);
        Work();
    }

    [[nodiscard]] std::ptrdiff_t FailuresOf(std::string_view path) const
    {
        return std::ranges::count(Held.Assets.LoadFailures(), path, &AssetSystem::LoadFailure::Path);
    }

    [[nodiscard]] AnimBoundRig Bound() const
    {
        return BindAnimRig(Held.DataAssets, nullptr, &Held.Skeletons, Held.DataAssets.Find(kRig), World{});
    }
};
} // namespace

TEST(OptionalDependency, ARigLoadsWithoutAnAnatomyThatDoesNotAndHasItOnceItIsMended)
{
    for (const bool ahead : { false, true })
    {
        SCOPED_TRACE(ahead ? "preloaded" : "at once");
        Assets assets;
        assets.Add(kRig, RigWith());
        const auto anatomy = assets.Add(kAnatomy, AnatomyWithShape("capsul"));

        const AssetLease rig = assets.Load(kRig, ahead);
        ASSERT_TRUE(rig.IsValid());
        EXPECT_EQ(assets.FailuresOf(kAnatomy), 1) << "it is told of";
        EXPECT_EQ(assets.FailuresOf(kRig), 0);
        const AnimBoundRig without = assets.Bound();
        EXPECT_FALSE(without.Anatomy.IsValid());
        const auto told = std::ranges::find(without.Diagnostics, "anim.rig.anatomy_unavailable", &AnimDiagnostic::Code);
        ASSERT_NE(told, without.Diagnostics.end());
        EXPECT_EQ(told->Severity, AnimDiagnosticSeverity::Warning) << "an error would stop the rig";

        anatomy->Write(AnatomyWithShape("capsule"));
        assets.Changed("figure/figure.anatomy.sdata");
        EXPECT_TRUE(assets.Bound().Anatomy.IsValid());
        EXPECT_EQ(assets.FailuresOf(kAnatomy), 0);
    }
}

TEST(OptionalDependency, MendingWhatTheAnatomyExtendsGivesTheRigItsAnatomy)
{
    for (const bool ahead : { false, true })
    {
        SCOPED_TRACE(ahead ? "preloaded" : "at once");
        Assets assets;
        assets.Add(kRig, RigWith());
        assets.Add(kAnatomy, R"({ "type": "anatomy", "version": 1, "extends": "asset://figure/base.anatomy.sdata",
            "data": {} })");
        const auto base = assets.Add("asset://figure/base.anatomy.sdata", "{ not a definition");

        const AssetLease rig = assets.Load(kRig, ahead);
        ASSERT_TRUE(rig.IsValid());
        EXPECT_FALSE(assets.Bound().Anatomy.IsValid());

        base->Write(AnatomyWithShape("capsule"));
        assets.Changed("figure/base.anatomy.sdata");
        EXPECT_TRUE(assets.Bound().Anatomy.IsValid());
        EXPECT_EQ(assets.FailuresOf(kAnatomy), 0);
    }
}

TEST(OptionalDependency, WhatIsAlsoRequiredIsStillRequired)
{
    const AssetRef both{ AssetType::Data, std::string(kAnatomy) };
    AssetStaging staging;
    staging.Dependencies = { both, both };
    staging.OptionalDependencies = { both };
    EXPECT_TRUE(staging.GoWithout(both, { both.Path }));
    EXPECT_EQ(staging.Dependencies.size(), 1u);
    EXPECT_FALSE(staging.GoWithout(both, { both.Path }));
}

TEST(OptionalDependency, ARigLoadsWithoutAnAnatomyThatIsNowhere)
{
    for (const bool ahead : { false, true })
    {
        SCOPED_TRACE(ahead ? "preloaded" : "at once");
        Assets assets;
        assets.Add(kRig, RigWith());
        EXPECT_TRUE(assets.Load(kRig, ahead).IsValid());
        EXPECT_EQ(assets.FailuresOf(kAnatomy), 1);
    }
}

TEST(OptionalDependency, WhatARigCannotDoWithoutStillFailsIt)
{
    for (const bool ahead : { false, true })
    {
        SCOPED_TRACE(ahead ? "preloaded" : "at once");
        Assets assets;
        assets.Add(kRig, RigWith(R"("slot_maps": [ "asset://figure/figure.slots.sdata" ],)"));
        assets.Add(kAnatomy, AnatomyWithShape("capsul"));
        assets.Add(kSlots, R"({ "type": "animation.slot_map", "version": 1, "data": { "rows": 3 } })");
        EXPECT_FALSE(assets.Load(kRig, ahead).IsValid());
        EXPECT_EQ(assets.FailuresOf(kRig), 1);
    }
}
