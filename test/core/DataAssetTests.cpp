#include <core/assets/LooseFile.h>
#include <assets/data/DataAssetCache.h>
#include <assets/data/DataAssetLease.h>
#include <assets/data/DataAssetSubtype.h>
#include <assets/data/DataAssetLoader.h>
#include <assets/data/DataAssetTypeRegistry.h>
#include <assets/cook/AssetImporter.h>
#include <assets/hotreload/AssetHotReloader.h>
#include <assets/runtime/AssetSystem.h>
#include <assets/runtime/RegisterAssetKind.h>
#include <core/assets/AssetKindRegistry.h>
#include <core/assets/AssetRegistry.h>
#include <core/assets/AssetContent.h>
#include <core/logging/LoggingProvider.h>
#include <core/metadata/DataSchema.h>
#include <jobs/AsyncTaskQueue.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>

namespace
{
    struct TestDefinition
    {
        double Speed = 0.0;
        std::string Label;
    };

    DataSchema MakeSchema()
    {
        DataFieldSchema speed;
        speed.Key = "speed";
        speed.DisplayName = "Speed";
        speed.Summary = "Movement speed.";
        speed.Description = "The authored speed used by the test definition.";
        speed.Units = "m/s";
        speed.Kind = DataFieldKind::Float;
        speed.Numeric.Minimum = 0.0;
        speed.Numeric.Maximum = 100.0;

        DataFieldSchema label;
        label.Key = "label";
        label.DisplayName = "Label";
        label.Kind = DataFieldKind::String;

        DataFieldSchema dependency;
        dependency.Key = "dependency";
        dependency.DisplayName = "Dependency";
        dependency.Kind = DataFieldKind::AssetRef;
        dependency.Required = false;

        DataFieldSchema root;
        root.Kind = DataFieldKind::Record;
        root.Children = { std::move(speed), std::move(label), std::move(dependency) };

        DataSchema schema;
        schema.TypeName = "test.definition";
        schema.DisplayName = "Test Definition";
        schema.Description = "Headless structured data test subtype.";
        schema.Root = std::move(root);
        return schema;
    }

    DataAssetTypeRegistration MakeType()
    {
        DataAssetTypeRegistration registration;
        registration.Name = "test.definition";
        registration.CurrentVersion = 1;
        registration.Compile = [](const JsonValue& data)
        {
            DataAssetCompileResult result;
            const JsonValue* speed = data.Find("speed");
            const JsonValue* label = data.Find("label");
            if (speed == nullptr || label == nullptr)
            {
                result.Error = "required test fields are missing";
                return result;
            }

            auto compiled = std::make_shared<TestDefinition>();
            compiled->Speed = speed->AsNumber();
            compiled->Label = label->AsString();
            result.Value = std::move(compiled);

            if (const JsonValue* dependency = data.Find("dependency"))
            {
                result.Dependencies.push_back(AssetRef{
                    .Type = AssetType::Material,
                    .Path = dependency->AsString(),
                });
            }
            return result;
        };
        return registration;
    }

    class TempDataFile
    {
    public:
        TempDataFile()
        {
            // ctest runs each case in its own process, so a per-process
            // counter alone repeats the same name in every case and two cases
            // running in parallel share one file. The case name disambiguates.
            static int counter = 0;
            std::string caseName = "unknown";
            if (const auto* info = testing::UnitTest::GetInstance()->current_test_info())
                caseName = std::string(info->test_suite_name()) + "_" + info->name();

            File = std::filesystem::temp_directory_path() /
                   ("sencha_data_asset_" + caseName + "_"
                    + std::to_string(++counter) + ".sdata");
        }

        ~TempDataFile()
        {
            std::error_code ec;
            std::filesystem::remove(File, ec);
        }

        void Write(std::string_view text) const
        {
            std::ofstream out(File, std::ios::trunc);
            out << text;
        }

        AssetRecord Record() const
        {
            return AssetRecord{
                .Type = AssetType::Data,
                .SourceKind = AssetSourceKind::File,
                .Path = "asset://data/test/definition.sdata",
                .Content = LooseFile(File.generic_string()),
            };
        }

        std::filesystem::path File;
    };
}

TEST(DataSchema, ReportsExactPathsAndConstraints)
{
    const DataSchema schema = MakeSchema();
    const JsonValue value = JsonValue::Object{
        { "speed", JsonValue(120.0) },
        { "label", JsonValue("too fast") },
        { "unknown", JsonValue(true) },
    };

    std::vector<DataValidationError> errors;
    EXPECT_FALSE(ValidateDataAgainstSchema(value, schema, errors));
    ASSERT_EQ(errors.size(), 2u);
    EXPECT_EQ(errors[0].Path, "$.speed");
    EXPECT_EQ(errors[1].Path, "$.unknown");
}

TEST(DataAsset, LoadsTypedValueAndReportsDependencies)
{
    LoggingProvider logging;
    DataAssetTypeRegistry types;
    DataSchemaRegistry schemas;
    DataAssetCache cache;
    ASSERT_TRUE(types.Register(MakeType()));
    ASSERT_TRUE(schemas.Register(MakeSchema()));

    DataAssetLoader loader(logging, &types, &schemas, &cache);
    TempDataFile file;
    file.Write(R"({
        "type": "test.definition",
        "version": 1,
        "data": {
            "speed": 8.5,
            "label": "runner",
            "dependency": "asset://materials/test/runner.smat"
        }
    })");

    AssetStaging staged = loader.LoadStaged(file.Record(), AssetCatalog{});
    ASSERT_TRUE(staged.IsValid()) << staged.Error;
    ASSERT_EQ(staged.Dependencies.size(), 1u);
    EXPECT_EQ(staged.Dependencies[0].Type, AssetType::Material);

    // A value holds what it declared, so committing one that declares a
    // dependency needs the front door to load it; the bare commit refuses
    // rather than register the value without it.
    EXPECT_FALSE(loader.CommitTyped(std::move(staged)).IsValid());
    EXPECT_FALSE(cache.Find(file.Record().Path).IsValid());

    file.Write(R"({
        "type": "test.definition",
        "version": 1,
        "data": { "speed": 8.5, "label": "runner" }
    })");
    AssetStaging independent = loader.LoadStaged(file.Record(), AssetCatalog{});
    ASSERT_TRUE(independent.IsValid()) << independent.Error;
    EXPECT_TRUE(independent.Dependencies.empty());

    // The lease is what generic orchestration would hold; taking it here
    // pins the same reference the commit created.
    AssetLease committed =
        AssetLease::Adopt(AssetType::Data, cache,
                          loader.CommitTyped(std::move(independent)).ToToken());
    ASSERT_TRUE(committed.IsValid());

    const DataAssetHandle handle = cache.Find(file.Record().Path);
    ASSERT_TRUE(handle.IsValid());
    const TestDefinition* value = cache.TryGet<TestDefinition>(handle, "test.definition");
    ASSERT_NE(value, nullptr);
    EXPECT_DOUBLE_EQ(value->Speed, 8.5);
    EXPECT_EQ(value->Label, "runner");
    EXPECT_EQ(cache.GetReloadVersion(handle), 1u);

    // The lease is the only reference: dropping it frees the entry.
    committed.Reset();
    EXPECT_FALSE(cache.Find(file.Record().Path).IsValid());
}

// A data asset that names another by id compiles with the path that asset is at
// now, read from the snapshot the owner took; without the id known, the hint.
TEST(DataAsset, AReferenceByIdCompilesAtItsAssetsCurrentPath)
{
    LoggingProvider logging;
    DataAssetTypeRegistry types;
    DataSchemaRegistry schemas;
    DataAssetCache cache;
    ASSERT_TRUE(types.Register(MakeType()));
    ASSERT_TRUE(schemas.Register(MakeSchema()));

    DataAssetLoader loader(logging, &types, &schemas, &cache);
    TempDataFile file;
    file.Write(R"({
        "type": "test.definition",
        "version": 1,
        "data": {
            "speed": 1,
            "label": "runner",
            "dependency": { "id": "00000000000000d1", "path": "asset://materials/old.smat" }
        }
    })");

    AssetRegistry registry(logging);
    ASSERT_TRUE(registry.Register(AssetRecord{ .Type = AssetType::Material, .SourceKind = AssetSourceKind::Procedural,
                                               .Path = "asset://materials/new.smat", .Id = AssetId{ 0xd1 } }));
    const AssetStaging moved = loader.LoadStaged(file.Record(), *registry.CatalogSnapshot());
    ASSERT_TRUE(moved.IsValid()) << moved.Error;
    ASSERT_EQ(moved.Dependencies.size(), 1u);
    EXPECT_EQ(moved.Dependencies[0].Path, "asset://materials/new.smat");

    const AssetStaging unknown = loader.LoadStaged(file.Record(), AssetCatalog{});
    ASSERT_TRUE(unknown.IsValid()) << unknown.Error;
    EXPECT_EQ(unknown.Dependencies[0].Path, "asset://materials/old.smat");
}

// A hot reload stages through the same door as a load, so a reference that
// names its asset by id alone reads where that asset is now.
TEST(DataAssetHotReload, AReferenceByIdAloneResolvesToItsAssetsCurrentPath)
{
    LoggingProvider logging;
    AssetRegistry registry(logging);
    DataAssetTypeRegistry types;
    DataAssetCache cache;
    DataAssetTypeRegistration pointer;
    pointer.Name = "test.pointer";
    pointer.CurrentVersion = 1;
    pointer.Compile = [](const JsonValue& data)
    {
        const JsonValue* target = data.Find("target");
        DataAssetCompileResult result;
        result.Value = std::make_shared<std::string>(target != nullptr && target->IsString() ? target->AsString() : "");
        return result;
    };
    ASSERT_TRUE(types.Register(std::move(pointer)));
    DataAssetLoader loader(logging, &types, nullptr, &cache);
    AssetSystem assets(logging, registry);
    RegisterAssetKind(assets, AssetType::Data, loader, &cache);

    const std::string target = "asset://materials/new.smat";
    ASSERT_TRUE(registry.Register(AssetRecord{ .Type = AssetType::Material,
                                               .SourceKind = AssetSourceKind::File,
                                               .Path = target,
                                               .Content = LooseFile("new.smat") }));
    ASSERT_TRUE(registry.AssignId(target, AssetId{ 0xd1 }));

    TempDataFile file;
    file.Write(R"({"type":"test.pointer","version":1,"data":{"target":"asset://materials/new.smat"}})");
    ASSERT_TRUE(registry.Register(file.Record()));
    const AssetLease lease = assets.LoadLease(file.Record().Path, AssetType::Data);
    ASSERT_TRUE(lease.IsValid());

    file.Write(R"({"type":"test.pointer","version":1,"data":{"target":{"id":"00000000000000d1"}}})");
    AssetImporterRegistry importers;
    AsyncTaskQueue tasks{ 0 };
    AssetHotReloader reloader(logging, assets, registry, importers, tasks,
                              std::filesystem::temp_directory_path().generic_string());
    reloader.ReloadSource("data/test/definition.sdata");
    (void)tasks.PumpWork();
    (void)tasks.DrainCompletions();

    const DataAssetHandle handle = cache.Find(file.Record().Path);
    ASSERT_EQ(cache.GetReloadVersion(handle), 2u) << "the edit was not reloaded";
    const std::string* resolved = cache.TryGet<std::string>(handle, "test.pointer");
    ASSERT_NE(resolved, nullptr);
    EXPECT_EQ(*resolved, target) << "the reload compiled the reference without knowing where its asset is";
}

TEST(DataAssetLease, LeasesOnFirstGetAndReadsTheCompiledValue)
{
    LoggingProvider logging;
    AssetRegistry registry(logging);
    DataAssetTypeRegistry types;
    DataAssetCache cache;
    DataAssetTypeRegistration text;
    text.Name = "test.text";
    text.CurrentVersion = 1;
    text.Compile = [](const JsonValue& data) {
        DataAssetCompileResult result;
        result.Value = std::make_shared<std::string>(data.Find("value")->AsString());
        return result;
    };
    ASSERT_TRUE(types.Register(std::move(text)));
    DataAssetLoader loader(logging, &types, nullptr, &cache);
    AssetSystem assets(logging, registry);
    RegisterAssetKind(assets, AssetType::Data, loader, &cache);

    TempDataFile file;
    file.Write(R"({"type":"test.text","version":1,"data":{"value":"hello"}})");
    ASSERT_TRUE(registry.Register(file.Record()));

    DataAssetLease<std::string> lease(file.Record().Path, "test.text");
    EXPECT_FALSE(lease.Handle().IsValid()) << "nothing is leased before the first Get";
    EXPECT_EQ(lease.Peek(cache), nullptr) << "Peek never leases";
    const std::string* value = lease.Get(assets, cache);
    ASSERT_NE(value, nullptr);
    EXPECT_EQ(*value, "hello");
    EXPECT_TRUE(lease.Handle().IsValid());
    EXPECT_EQ(lease.Peek(cache), value);

    DataAssetLease<std::string> wrongType(file.Record().Path, "test.other");
    EXPECT_EQ(wrongType.Get(assets, cache), nullptr) << "a value of another type is not read as this one";
}

// A load refused because something it depends on did not load says which.
TEST(DataAssetKind, AFailedDependencyIsNamedInTheLoadFailure)
{
    LoggingProvider logging;
    AssetRegistry registry(logging);
    DataAssetTypeRegistry types;
    DataSchemaRegistry schemas;
    DataAssetCache cache;
    ASSERT_TRUE(types.Register(MakeType()));
    ASSERT_TRUE(schemas.Register(MakeSchema()));
    DataAssetLoader loader(logging, &types, &schemas, &cache);
    AssetSystem assets(logging, registry);
    RegisterAssetKind(assets, AssetType::Data, loader, &cache);

    TempDataFile file;
    file.Write(R"({"type":"test.definition","version":1,
                   "data":{"speed":1,"label":"x","dependency":"asset://materials/absent.smat"}})");
    ASSERT_TRUE(registry.Register(file.Record()));

    EXPECT_FALSE(assets.LoadLease(file.Record().Path, AssetType::Data).IsValid());
    const auto failure = std::ranges::find(assets.LoadFailures(), file.Record().Path, &AssetSystem::LoadFailure::Path);
    ASSERT_NE(failure, assets.LoadFailures().end());
    EXPECT_NE(failure->Reason.find("depends on 'asset://materials/absent.smat'"), std::string::npos) << failure->Reason;
}

TEST(DataAsset, HotReloadPreservesHandleAndIncrementsVersion)
{
    LoggingProvider logging;
    DataAssetTypeRegistry types;
    DataSchemaRegistry schemas;
    DataAssetCache cache;
    ASSERT_TRUE(types.Register(MakeType()));
    ASSERT_TRUE(schemas.Register(MakeSchema()));

    DataAssetLoader loader(logging, &types, &schemas, &cache);
    TempDataFile file;
    file.Write(R"({"type":"test.definition","version":1,
                   "data":{"speed":4.0,"label":"before"}})");

    ASSERT_TRUE(loader.CommitTyped(loader.LoadStaged(file.Record(), AssetCatalog{})).IsValid());
    const DataAssetHandle handle = cache.Find(file.Record().Path);
    ASSERT_TRUE(handle.IsValid());

    file.Write(R"({"type":"test.definition","version":1,
                   "data":{"speed":12.0,"label":"after"}})");
    AssetStaging reload = loader.LoadStaged(file.Record(), AssetCatalog{});
    ASSERT_TRUE(reload.IsValid()) << reload.Error;
    ASSERT_TRUE(loader.CommitReload(std::move(reload)));

    EXPECT_EQ(cache.Find(file.Record().Path), handle);
    EXPECT_EQ(cache.GetReloadVersion(handle), 2u);
    const TestDefinition* value = cache.TryGet<TestDefinition>(handle, "test.definition");
    ASSERT_NE(value, nullptr);
    EXPECT_DOUBLE_EQ(value->Speed, 12.0);
    EXPECT_EQ(value->Label, "after");
}

TEST(DataAsset, RejectsUnknownSubtypeAndSchemaViolation)
{
    LoggingProvider logging;
    DataAssetTypeRegistry types;
    DataSchemaRegistry schemas;
    DataAssetCache cache;
    ASSERT_TRUE(types.Register(MakeType()));
    ASSERT_TRUE(schemas.Register(MakeSchema()));

    DataAssetLoader loader(logging, &types, &schemas, &cache);
    TempDataFile file;

    file.Write(R"({"type":"missing.type","version":1,"data":{}})");
    AssetStaging unknown = loader.LoadStaged(file.Record(), AssetCatalog{});
    EXPECT_FALSE(unknown.IsValid());
    EXPECT_NE(unknown.Error.find("unknown data asset subtype"), std::string::npos);

    file.Write(R"({"type":"test.definition","version":1,
                   "data":{"speed":200.0,"label":"invalid"}})");
    AssetStaging invalid = loader.LoadStaged(file.Record(), AssetCatalog{});
    EXPECT_FALSE(invalid.IsValid());
    EXPECT_NE(invalid.Error.find("$.data.speed"), std::string::npos);
}

TEST(DataAsset, EveryFailedLoadNamesItsFile)
{
    LoggingProvider logging;
    DataAssetTypeRegistry types;
    DataSchemaRegistry schemas;
    DataAssetCache cache;
    ASSERT_TRUE(types.Register(MakeType()));
    ASSERT_TRUE(schemas.Register(MakeSchema()));
    DataAssetLoader loader(logging, &types, &schemas, &cache);
    TempDataFile file;
    for (const char* broken : { R"({"type":"test.definition",)", R"({"type":"missing.type","version":1,"data":{}})",
                                R"({"type":"test.definition","version":1,"data":{"speed":200.0,"label":"x"}})",
                                R"({"type":"test.definition","version":1,"abstract":true,"data":{}})" })
    {
        file.Write(broken);
        const AssetStaging staged = loader.LoadStaged(file.Record(), AssetCatalog{});
        EXPECT_FALSE(staged.IsValid()) << broken;
        EXPECT_NE(staged.Error.find(file.Record().Path), std::string::npos) << staged.Error;
    }
}

TEST(DataAssetKind, RegisteringTheKindMakesItVisibleThroughTheFrontDoor)
{
    LoggingProvider logging;
    AssetRegistry registry(logging);
    DataAssetTypeRegistry types;
    DataSchemaRegistry schemas;
    DataAssetCache cache;
    ASSERT_TRUE(types.Register(MakeType()));
    ASSERT_TRUE(schemas.Register(MakeSchema()));

    DataAssetLoader loader(logging, &types, &schemas, &cache);

    // No caches: the front door knows nothing about structured data until the
    // kind is registered, which is what a game-defined kind relies on.
    AssetSystem assets(logging, registry);
    EXPECT_EQ(assets.LoaderFor(AssetType::Data), nullptr);

    AssetKindRegistration kind = MakeBuiltinAssetKind(AssetType::Data);
    kind.Stager = &loader;
    kind.Store = &cache;
    kind.Commit = [&](AssetStaging&& staged) -> AssetLease
    {
        const DataAssetHandle handle = loader.CommitTyped(std::move(staged));
        if (!handle.IsValid())
            return {};
        return AssetLease::Adopt(AssetType::Data, cache, handle.ToToken());
    };
    ASSERT_TRUE(assets.Kinds().Register(std::move(kind)));

    TempDataFile file;
    file.Write(R"({"type":"test.definition","version":1,
                   "data":{"speed":3.0,"label":"registered"}})");
    ASSERT_TRUE(registry.Register(file.Record()));

    // Stage and commit entirely through the front door: no caller names
    // DataAssetLoader or DataAssetCache.
    IAssetStager* stager = assets.LoaderFor(AssetType::Data);
    ASSERT_NE(stager, nullptr);
    EXPECT_FALSE(assets.IsResident(file.Record().Path, AssetType::Data));

    AssetLease lease = std::move(assets.Commit(stager->LoadStaged(file.Record(), AssetCatalog{})).Handle);
    ASSERT_TRUE(lease.IsValid());
    EXPECT_TRUE(assets.IsResident(file.Record().Path, AssetType::Data));

    // The extension registers with the kind, so a scan classifies .sdata too.
    EXPECT_EQ(assets.Kinds().FindTypeByExtension(".sdata"), AssetType::Data);

    lease.Reset();
    EXPECT_FALSE(assets.IsResident(file.Record().Path, AssetType::Data));
}

TEST(DataAssetKind, AFailedLoadKeepsItsReasonUntilTheAssetLoads)
{
    LoggingProvider logging;
    AssetRegistry registry(logging);
    DataAssetTypeRegistry types;
    DataSchemaRegistry schemas;
    DataAssetCache cache;
    ASSERT_TRUE(types.Register(MakeType()));
    ASSERT_TRUE(schemas.Register(MakeSchema()));
    DataAssetLoader loader(logging, &types, &schemas, &cache);
    AssetSystem assets(logging, registry);
    AssetKindRegistration kind = MakeBuiltinAssetKind(AssetType::Data);
    kind.Stager = &loader;
    kind.Store = &cache;
    kind.Commit = [&](AssetStaging&& staged) -> AssetLease
    {
        const DataAssetHandle handle = loader.CommitTyped(std::move(staged));
        return handle.IsValid() ? AssetLease::Adopt(AssetType::Data, cache, handle.ToToken()) : AssetLease{};
    };
    ASSERT_TRUE(assets.Kinds().Register(std::move(kind)));

    TempDataFile file;
    ASSERT_TRUE(registry.Register(file.Record()));
    file.Write(R"({"type":"test.definition","version":1,"data":{"speed":200.0,"label":"invalid"}})");
    const std::uint64_t before = assets.LoadFailuresVersion();
    EXPECT_FALSE(assets.LoadLease(file.Record().Path, AssetType::Data).IsValid());
    ASSERT_EQ(assets.LoadFailures().size(), 1u);
    EXPECT_EQ(assets.LoadFailures()[0].Path, file.Record().Path);
    EXPECT_NE(assets.LoadFailures()[0].Reason.find("$.data.speed"), std::string::npos);
    EXPECT_NE(assets.LoadFailuresVersion(), before);

    file.Write(R"({"type":"test.definition","version":1,"data":{"speed":3.0,"label":"fixed"}})");
    AssetLease lease = assets.LoadLease(file.Record().Path, AssetType::Data);
    EXPECT_TRUE(lease.IsValid());
    EXPECT_TRUE(assets.LoadFailures().empty());
}

// The envelope peek: what a picker asks before an asset has been chosen, and
// so before it can be loaded, validated, or made resident.
TEST(DataAssetSubtype, ReadsTheDeclaredTypeAndNothingElse)
{
    struct Case
    {
        const char* Name;
        std::string_view Json;
        const char* Expected;
    };
    const Case cases[] = {
        { "envelope", R"({"type":"movement.profile","version":1,"data":{}})",
          "movement.profile" },
        { "type only", R"({"type":"input.profile"})", "input.profile" },
        { "no type", R"({"version":1,"data":{}})", "" },
        { "type is not a string", R"({"type":7})", "" },
        { "root is not an object", R"(["movement.profile"])", "" },
        { "malformed", R"({"type":)", "" },
        { "empty", "", "" },
    };

    for (const Case& c : cases)
        EXPECT_EQ(PeekDataAssetSubtype(c.Json), c.Expected) << c.Name;
}

// The same answer read through the asset source, which is how an authoring
// surface asks it about a registered but unloaded asset.
TEST(DataAssetSubtype, ReadsThroughTheAssetSource)
{
    TempDataFile file;
    file.Write(R"({"type":"test.definition","version":1,"data":{}})");
    EXPECT_EQ(PeekDataAssetSubtype(file.Record()), "test.definition");

    AssetRecord missing = file.Record();
    missing.Content = LooseFile("/nonexistent/sencha/peek.sdata");
    EXPECT_EQ(PeekDataAssetSubtype(missing), "");
}

TEST(DataSchema, ASchemaWhoseRecordRepeatsAKeyIsRefused)
{
    const auto member = [](std::string key) {
        DataFieldSchema field;
        field.Kind = DataFieldKind::Float;
        field.Key = std::move(key);
        return field;
    };
    DataSchema schema;
    schema.TypeName = "test.repeats";
    schema.Root.Kind = DataFieldKind::Record;
    DataFieldSchema inner;
    inner.Kind = DataFieldKind::Record;
    inner.Key = "inner";
    inner.Children = { member("speed"), member("speed") };
    schema.Root.Children = { member("speed"), inner };

    DataSchemaRegistry schemas;
    EXPECT_FALSE(schemas.Register(schema)) << "a record repeating a key was accepted";
    schema.Root.Children.back().Children.pop_back();
    EXPECT_TRUE(schemas.Register(schema)) << "the same key in two records is not a repeat";
}
