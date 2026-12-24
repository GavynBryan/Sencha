#include <core/assets/LooseFile.h>
#include <assets/material/MaterialAssetLoader.h>
#include <assets/material/MaterialLoader.h>
#include <assets/material/MaterialWriter.h>
#include <assets/runtime/AssetSystem.h>
#include <assets/runtime/RegisterAssetKind.h>
#include <core/assets/AssetLease.h>
#include <core/assets/AssetRegistry.h>
#include <core/handle/ILifetimeOwner.h>
#include <core/json/JsonParser.h>
#include <core/logging/LoggingProvider.h>
#include <render/MaterialCache.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>

namespace
{
    JsonValue ParseOrDie(std::string_view text)
    {
        std::optional<JsonValue> json = JsonParse(std::string(text));
        EXPECT_TRUE(json.has_value());
        return json.value_or(JsonValue{});
    }

    // Stand-in for TextureCache on the far side of TextureCacheHandle:
    // counts lifetime traffic so the material-to-texture release chain can be
    // asserted without a GPU.
    class CountingLifetimeOwner final : public ILifetimeOwner
    {
    public:
        void Attach(uint64_t) override { ++Attached; }
        void Detach(uint64_t) override { ++Detached; }

        int Attached = 0;
        int Detached = 0;
    };

    class TempFile
    {
    public:
        explicit TempFile(std::string_view contents)
        {
            static int counter = 0;
            Path = std::filesystem::temp_directory_path() /
                   ("sencha_material_test_" + std::to_string(++counter) + ".smat");
            std::ofstream file(Path, std::ios::trunc);
            file << contents;
        }

        ~TempFile()
        {
            std::error_code ec;
            std::filesystem::remove(Path, ec);
        }

        std::filesystem::path Path;
    };
} // namespace

// -- ParseMaterialJson --------------------------------------------------------

TEST(MaterialLoader, ParsesFullSchema)
{
    const JsonValue json = ParseOrDie(R"({
        "version": 2,
        "base_color_factor": [0.5, 0.25, 0.75, 1.0],
        "base_color_texture": "asset://textures/dev/base.png",
        "normal_texture": "asset://textures/dev/normal.png",
        "normal_scale": 0.8,
        "orm_texture": "asset://textures/dev/orm.png",
        "roughness_factor": 0.4,
        "metallic_factor": 0.9,
        "emissive_factor": [0.1, 0.2, 0.3],
        "emissive_texture": "asset://textures/dev/glow.png",
        "alpha_mode": "mask",
        "alpha_cutoff": 0.33
    })");

    MaterialDescription desc;
    MaterialParseError error;
    ASSERT_TRUE(ParseMaterialJson(json, desc, &error)) << error.Message;

    EXPECT_FLOAT_EQ(desc.BaseColorFactor.X, 0.5f);
    EXPECT_FLOAT_EQ(desc.BaseColorFactor.Y, 0.25f);
    EXPECT_FLOAT_EQ(desc.BaseColorFactor.Z, 0.75f);
    EXPECT_FLOAT_EQ(desc.BaseColorFactor.W, 1.0f);
    EXPECT_EQ(desc.BaseColorTexture.Type, AssetType::Texture);
    EXPECT_EQ(desc.BaseColorTexture.Path, "asset://textures/dev/base.png");
    EXPECT_EQ(desc.NormalTexture.Path, "asset://textures/dev/normal.png");
    EXPECT_FLOAT_EQ(desc.NormalScale, 0.8f);
    EXPECT_EQ(desc.OrmTexture.Path, "asset://textures/dev/orm.png");
    EXPECT_FLOAT_EQ(desc.RoughnessFactor, 0.4f);
    EXPECT_FLOAT_EQ(desc.MetallicFactor, 0.9f);
    EXPECT_FLOAT_EQ(desc.EmissiveFactor.X, 0.1f);
    EXPECT_FLOAT_EQ(desc.EmissiveFactor.Y, 0.2f);
    EXPECT_FLOAT_EQ(desc.EmissiveFactor.Z, 0.3f);
    EXPECT_EQ(desc.EmissiveTexture.Path, "asset://textures/dev/glow.png");
    EXPECT_EQ(desc.AlphaMode, MaterialAlphaMode::Mask);
    EXPECT_FLOAT_EQ(desc.AlphaCutoff, 0.33f);
}

TEST(MaterialLoader, VersionOnlyYieldsNeutralDefaults)
{
    MaterialDescription desc;
    ASSERT_TRUE(ParseMaterialJson(ParseOrDie(R"({"version": 2})"), desc));

    EXPECT_FLOAT_EQ(desc.BaseColorFactor.X, 1.0f);
    EXPECT_FLOAT_EQ(desc.BaseColorFactor.W, 1.0f);
    EXPECT_FALSE(desc.BaseColorTexture.IsValid());
    EXPECT_FALSE(desc.NormalTexture.IsValid());
    EXPECT_FALSE(desc.OrmTexture.IsValid());
    EXPECT_FALSE(desc.EmissiveTexture.IsValid());
    EXPECT_FLOAT_EQ(desc.NormalScale, 1.0f);
    EXPECT_FLOAT_EQ(desc.RoughnessFactor, 1.0f);
    EXPECT_FLOAT_EQ(desc.MetallicFactor, 0.0f);
    EXPECT_FLOAT_EQ(desc.SpecularIntensity, 0.5f);
    EXPECT_FLOAT_EQ(desc.EmissiveStrength, 1.0f);
    EXPECT_EQ(desc.AlphaMode, MaterialAlphaMode::Opaque);
    EXPECT_FLOAT_EQ(desc.AlphaCutoff, 0.5f);
}

TEST(MaterialLoader, RejectsUnknownKey)
{
    MaterialDescription desc;
    MaterialParseError error;
    EXPECT_FALSE(ParseMaterialJson(
        ParseOrDie(R"({"version": 2, "base_colour_factor": [1, 1, 1, 1]})"), desc, &error));
    EXPECT_NE(error.Message.find("base_colour_factor"), std::string::npos);
}

TEST(MaterialLoader, RejectsMissingOrWrongVersion)
{
    MaterialDescription desc;
    EXPECT_FALSE(ParseMaterialJson(ParseOrDie(R"({})"), desc));
    EXPECT_FALSE(ParseMaterialJson(ParseOrDie(R"({"version": 1})"), desc));
    EXPECT_FALSE(ParseMaterialJson(ParseOrDie(R"({"version": 3})"), desc));
}

TEST(MaterialLoader, RejectsWrongFactorArity)
{
    MaterialDescription desc;
    EXPECT_FALSE(ParseMaterialJson(
        ParseOrDie(R"({"version": 2, "base_color_factor": [1, 1, 1]})"), desc));
    EXPECT_FALSE(ParseMaterialJson(
        ParseOrDie(R"({"version": 2, "emissive_factor": [1, 1, 1, 1]})"), desc));
}

TEST(MaterialLoader, RejectsInvalidTexturePathAndAlphaMode)
{
    MaterialDescription desc;
    EXPECT_FALSE(ParseMaterialJson(
        ParseOrDie(R"({"version": 2, "base_color_texture": "textures/no_prefix.png"})"), desc));
    EXPECT_FALSE(ParseMaterialJson(
        ParseOrDie(R"({"version": 2, "alpha_mode": "translucent"})"), desc));
}

TEST(MaterialLoader, ATargetTextureIsAcceptedAsWrittenAndNamesNoAsset)
{
    MaterialDescription desc;
    ASSERT_TRUE(ParseMaterialJson(ParseOrDie(R"({
        "version": 2,
        "emissive_texture": "target:ctx/diagnostic"
    })"), desc));
    EXPECT_EQ(desc.EmissiveTexture.Path, "target:ctx/diagnostic");
    EXPECT_FALSE(desc.EmissiveTexture.Id.IsValid());

    MaterialParseError error;
    EXPECT_FALSE(ParseMaterialJson(ParseOrDie(R"({ "version": 2, "emissive_texture": "target:" })"), desc, &error));
    EXPECT_NE(error.Message.find("names no target"), std::string::npos) << error.Message;
}

TEST(MaterialLoader, LoadFromFileReportsMissingFile)
{
    MaterialDescription desc;
    MaterialParseError error;
    EXPECT_FALSE(LoadMaterialFromFile("does/not/exist.smat", desc, &error));
    EXPECT_FALSE(error.Message.empty());
}

// -- MaterialCache owned-texture lifetime --------------------------------------

TEST(MaterialCacheOwnership, ReleasingMaterialReleasesOwnedTextures)
{
    CountingLifetimeOwner textures;
    MaterialCache materials;

    std::vector<TextureCacheHandle> owned;
    owned.emplace_back(&textures, TextureHandle{ 1 }, TextureCacheHandle::NoAttach);
    owned.emplace_back(&textures, TextureHandle{ 2 }, TextureCacheHandle::NoAttach);

    MaterialHandle handle =
        materials.Register("asset://materials/test/owned.smat", Material{}, std::move(owned));
    ASSERT_TRUE(handle.IsValid());
    EXPECT_EQ(textures.Detached, 0);

    materials.Destroy(handle);
    EXPECT_EQ(textures.Detached, 2);
}

TEST(MaterialCacheOwnership, NamesTheTexturesAMaterialHoldsUntilItIsLetGo)
{
    CountingLifetimeOwner textures;
    MaterialCache materials;
    std::vector<TextureCacheHandle> owned;
    owned.emplace_back(&textures, TextureHandle{ 4 }, TextureCacheHandle::NoAttach);
    const MaterialHandle handle =
        materials.Register("asset://materials/test/held.smat", Material{}, std::move(owned));

    ASSERT_EQ(materials.TexturesHeldBy(handle).size(), 1u);
    EXPECT_EQ(materials.TexturesHeldBy(handle)[0].GetToken(), TextureHandle{ 4 });
    materials.Destroy(handle);
    EXPECT_TRUE(materials.TexturesHeldBy(handle).empty());
}

TEST(MaterialCacheOwnership, DuplicateRegisterReleasesIncomingTextures)
{
    CountingLifetimeOwner textures;
    MaterialCache materials;

    MaterialHandle first = materials.Register("asset://materials/test/dup.smat", Material{});
    ASSERT_TRUE(first.IsValid());

    std::vector<TextureCacheHandle> owned;
    owned.emplace_back(&textures, TextureHandle{ 7 }, TextureCacheHandle::NoAttach);

    MaterialHandle second =
        materials.Register("asset://materials/test/dup.smat", Material{}, std::move(owned));
    EXPECT_EQ(second, first);
    EXPECT_EQ(textures.Detached, 1);
}

TEST(MaterialCacheOwnership, ADuplicateRegisterHoldsItsOwnReference)
{
    MaterialCache materials;
    const MaterialHandle first = materials.Register("asset://materials/test/twice.smat", Material{});
    const MaterialHandle second = materials.Register("asset://materials/test/twice.smat", Material{});
    ASSERT_EQ(second, first);

    materials.Release(first);
    EXPECT_NE(materials.Get(second), nullptr);
    materials.Release(second);
    EXPECT_EQ(materials.Get(second), nullptr);
}

TEST(MaterialCacheOwnership, CacheDestructionReleasesOwnedTextures)
{
    CountingLifetimeOwner textures;
    {
        MaterialCache materials;
        std::vector<TextureCacheHandle> owned;
        owned.emplace_back(&textures, TextureHandle{ 3 }, TextureCacheHandle::NoAttach);
        MaterialHandle handle =
            materials.Register("asset://materials/test/leak.smat", Material{}, std::move(owned));
        ASSERT_TRUE(handle.IsValid());
    }
    EXPECT_EQ(textures.Detached, 1);
}

// -- MaterialCache hot reload -------------------------------------------------

TEST(MaterialCacheReload, ReloadInPlaceSwapsValueAndReleasesOldTextures)
{
    CountingLifetimeOwner textures;
    MaterialCache materials;

    std::vector<TextureCacheHandle> first;
    first.emplace_back(&textures, TextureHandle{ 1 }, TextureCacheHandle::NoAttach);

    Material original;
    original.BaseColor = { 1.0f, 0.0f, 0.0f, 1.0f };
    MaterialHandle handle =
        materials.Register("asset://materials/test/reload.smat", original, std::move(first));
    ASSERT_TRUE(handle.IsValid());
    EXPECT_EQ(textures.Detached, 0);

    std::vector<TextureCacheHandle> second;
    second.emplace_back(&textures, TextureHandle{ 2 }, TextureCacheHandle::NoAttach);
    Material updated;
    updated.BaseColor = { 0.0f, 1.0f, 0.0f, 1.0f };

    ASSERT_TRUE(materials.ReloadInPlace(
        "asset://materials/test/reload.smat", updated, std::move(second)));

    // The handle is unchanged, the value is swapped, and the old texture ref
    // is released while the new one is retained.
    EXPECT_EQ(materials.Find("asset://materials/test/reload.smat"), handle);
    const Material* material = materials.Get(handle);
    ASSERT_NE(material, nullptr);
    EXPECT_FLOAT_EQ(material->BaseColor.Y, 1.0f);
    EXPECT_EQ(textures.Detached, 1);

    materials.Destroy(handle);
    EXPECT_EQ(textures.Detached, 2);
}

TEST(MaterialCacheReload, ReloadInPlaceOnAbsentEntryReleasesIncomingAndReturnsFalse)
{
    CountingLifetimeOwner textures;
    MaterialCache materials;

    std::vector<TextureCacheHandle> incoming;
    incoming.emplace_back(&textures, TextureHandle{ 9 }, TextureCacheHandle::NoAttach);

    EXPECT_FALSE(materials.ReloadInPlace(
        "asset://materials/test/ghost.smat", Material{}, std::move(incoming)));
    EXPECT_EQ(textures.Detached, 1);
}

// -- AssetSystem .smat file loading ------------------------------------------

namespace
{
    const AssetRecord MakeFileMaterialRecord(const std::filesystem::path& filePath,
                                             std::string_view assetPath)
    {
        return AssetRecord{
            .Type = AssetType::Material,
            .SourceKind = AssetSourceKind::File,
            .Path = std::string(assetPath),
            .Content = LooseFile(filePath.generic_string()),
        };
    }
} // namespace

TEST(AssetSystemMaterial, LoadsSmatFileWithNeutralTextureSlots)
{
    const TempFile file(R"({
        "version": 2,
        "base_color_factor": [1.0, 0.15, 0.1, 1.0],
        "base_color_texture": "asset://textures/dev/checker.png",
        "alpha_mode": "blend"
    })");

    LoggingProvider logging;
    AssetRegistry registry(logging);
    MaterialCache materials;
    MaterialAssetLoader loader(logging, &materials, nullptr);
    AssetSystem assets(logging, registry);
    RegisterAssetKind(assets, AssetType::Material, loader, &materials);

    ASSERT_TRUE(registry.Register(
        MakeFileMaterialRecord(file.Path, "asset://materials/dev/test.smat")));

    const AssetLease handle = assets.LoadLease("asset://materials/dev/test.smat", AssetType::Material);
    ASSERT_TRUE(handle.IsValid());

    const Material* material = materials.Get(MaterialHandle::FromToken(handle.OpaqueToken()));
    ASSERT_NE(material, nullptr);
    EXPECT_FLOAT_EQ(material->BaseColor.X, 1.0f);
    EXPECT_FLOAT_EQ(material->BaseColor.Y, 0.15f);
    EXPECT_FLOAT_EQ(material->BaseColor.Z, 0.1f);
    // No TextureCache: the slot stays at its neutral default rather than failing.
    EXPECT_EQ(material->BaseColorTextureIndex, UINT32_MAX);
    EXPECT_EQ(material->AlphaMode, MaterialAlphaMode::Blend);
}

TEST(AssetSystemMaterial, ATargetSlotResolvesThroughTheTableWithNoDependency)
{
    const TempFile file(R"({
        "version": 2,
        "emissive_texture": "target:ctx/diagnostic"
    })");

    LoggingProvider logging;
    AssetRegistry registry(logging);
    MaterialCache materials;
    materials.TargetTextures().SetUnpublishedIndex(5);
    MaterialAssetLoader loader(logging, &materials, nullptr);
    AssetSystem assets(logging, registry);
    RegisterAssetKind(assets, AssetType::Material, loader, &materials);

    ASSERT_TRUE(registry.Register(
        MakeFileMaterialRecord(file.Path, "asset://materials/dev/screen.smat")));

    // No texture asset named "target:..." exists; a dependency on one would fail the load.
    const AssetLease handle = assets.LoadLease("asset://materials/dev/screen.smat", AssetType::Material);
    ASSERT_TRUE(handle.IsValid());
    const Material* material = materials.Get(MaterialHandle::FromToken(handle.OpaqueToken()));
    ASSERT_NE(material, nullptr);

    const TargetTextureTable& targets = materials.TargetTextures();
    const TargetTextureId id = targets.Find("ctx/diagnostic");
    ASSERT_TRUE(id.IsValid());
    EXPECT_EQ(material->EmissiveTextureIndex, TargetTextureTable::EncodeSlot(id));
    EXPECT_EQ(targets.Resolve(material->EmissiveTextureIndex), 5u);
    materials.TargetTextures().Publish(id, 12);
    EXPECT_EQ(targets.Resolve(material->EmissiveTextureIndex), 12u);
}

TEST(MaterialWriter, ATargetTextureRoundTrips)
{
    MaterialDescription desc;
    ASSERT_TRUE(ParseMaterialJson(ParseOrDie(R"({ "version": 2, "base_color_texture": "target:ctx/diagnostic" })"), desc));
    MaterialDescription reread;
    ASSERT_TRUE(ParseMaterialJson(WriteMaterialJson(desc), reread));
    EXPECT_EQ(reread.BaseColorTexture.Path, "target:ctx/diagnostic");
}

TEST(AssetSystemMaterial, SecondLoadReturnsSameHandle)
{
    const TempFile file(R"({"version": 2, "base_color_factor": [0.1, 0.85, 0.45, 1.0]})");

    LoggingProvider logging;
    AssetRegistry registry(logging);
    MaterialCache materials;
    MaterialAssetLoader loader(logging, &materials, nullptr);
    AssetSystem assets(logging, registry);
    RegisterAssetKind(assets, AssetType::Material, loader, &materials);

    ASSERT_TRUE(registry.Register(
        MakeFileMaterialRecord(file.Path, "asset://materials/dev/dedup.smat")));

    const AssetLease first = assets.LoadLease("asset://materials/dev/dedup.smat", AssetType::Material);
    const AssetLease second = assets.LoadLease("asset://materials/dev/dedup.smat", AssetType::Material);
    ASSERT_TRUE(first.IsValid());
    EXPECT_EQ(first.OpaqueToken(), second.OpaqueToken());
}

TEST(AssetSystemMaterial, MalformedSmatFailsCleanly)
{
    const TempFile file(R"({"version": 2, "unknown_key": true})");

    LoggingProvider logging;
    AssetRegistry registry(logging);
    MaterialCache materials;
    MaterialAssetLoader loader(logging, &materials, nullptr);
    AssetSystem assets(logging, registry);
    RegisterAssetKind(assets, AssetType::Material, loader, &materials);

    ASSERT_TRUE(registry.Register(
        MakeFileMaterialRecord(file.Path, "asset://materials/dev/bad.smat")));

    EXPECT_FALSE(assets.LoadLease("asset://materials/dev/bad.smat", AssetType::Material).IsValid());
}

// -- MaterialWriter -----------------------------------------------------------

TEST(MaterialWriter, FullDescriptionRoundTrips)
{
    MaterialDescription desc;
    desc.BaseColorFactor = Vec4(0.5f, 0.25f, 0.75f, 0.9f);
    desc.BaseColorTexture = AssetRef{ AssetType::Texture, "asset://textures/dev/base.png" };
    desc.NormalTexture = AssetRef{ AssetType::Texture, "asset://textures/dev/normal.png" };
    desc.NormalScale = 0.8f;
    desc.OrmTexture = AssetRef{ AssetType::Texture, "asset://textures/dev/orm.png" };
    desc.RoughnessFactor = 0.4f;
    desc.MetallicFactor = 0.9f;
    desc.SpecularIntensity = 0.7f;
    desc.EmissiveFactor = Vec4(0.1f, 0.2f, 0.3f, 0.0f);
    desc.EmissiveTexture = AssetRef{ AssetType::Texture, "asset://textures/dev/glow.png" };
    desc.EmissiveStrength = 3.0f;
    desc.AlphaMode = MaterialAlphaMode::Mask;
    desc.AlphaCutoff = 0.35f;

    MaterialDescription parsed;
    MaterialParseError error;
    ASSERT_TRUE(ParseMaterialJson(WriteMaterialJson(desc), parsed, &error)) << error.Message;

    EXPECT_FLOAT_EQ(parsed.BaseColorFactor.X, 0.5f);
    EXPECT_FLOAT_EQ(parsed.BaseColorFactor.W, 0.9f);
    EXPECT_EQ(parsed.BaseColorTexture.Path, desc.BaseColorTexture.Path);
    EXPECT_EQ(parsed.BaseColorTexture.Type, AssetType::Texture);
    EXPECT_EQ(parsed.NormalTexture.Path, desc.NormalTexture.Path);
    EXPECT_FLOAT_EQ(parsed.NormalScale, 0.8f);
    EXPECT_EQ(parsed.OrmTexture.Path, desc.OrmTexture.Path);
    EXPECT_FLOAT_EQ(parsed.RoughnessFactor, 0.4f);
    EXPECT_FLOAT_EQ(parsed.MetallicFactor, 0.9f);
    EXPECT_FLOAT_EQ(parsed.SpecularIntensity, 0.7f);
    EXPECT_FLOAT_EQ(parsed.EmissiveFactor.X, 0.1f);
    EXPECT_FLOAT_EQ(parsed.EmissiveFactor.Z, 0.3f);
    EXPECT_EQ(parsed.EmissiveTexture.Path, desc.EmissiveTexture.Path);
    EXPECT_FLOAT_EQ(parsed.EmissiveStrength, 3.0f);
    EXPECT_EQ(parsed.AlphaMode, MaterialAlphaMode::Mask);
    EXPECT_FLOAT_EQ(parsed.AlphaCutoff, 0.35f);
}

TEST(MaterialWriter, DefaultDescriptionWritesOnlyVersion)
{
    const JsonValue json = WriteMaterialJson(MaterialDescription{});
    ASSERT_TRUE(json.IsObject());
    ASSERT_EQ(json.AsObject().size(), 1u);
    EXPECT_EQ(json.AsObject()[0].first, "version");

    // The minimal form still parses back to the defaults.
    MaterialDescription parsed;
    MaterialParseError error;
    ASSERT_TRUE(ParseMaterialJson(json, parsed, &error)) << error.Message;
    EXPECT_FLOAT_EQ(parsed.BaseColorFactor.X, 1.0f);
    EXPECT_TRUE(parsed.BaseColorTexture.Path.empty());
    EXPECT_FLOAT_EQ(parsed.SpecularIntensity, 0.5f);
    EXPECT_FLOAT_EQ(parsed.EmissiveStrength, 1.0f);
    EXPECT_EQ(parsed.AlphaMode, MaterialAlphaMode::Opaque);
}

TEST(MaterialWriter, SaveMaterialFileRoundTripsThroughDisk)
{
    MaterialDescription desc;
    desc.BaseColorFactor = Vec4(0.2f, 0.45f, 1.0f, 1.0f);
    desc.RoughnessFactor = 0.7f;

    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / "sencha_material_writer_roundtrip.smat";
    std::string error;
    ASSERT_TRUE(SaveMaterialFile(path.string(), desc, &error)) << error;

    MaterialDescription loaded;
    MaterialParseError parseError;
    ASSERT_TRUE(LoadMaterialFromFile(path.string(), loaded, &parseError)) << parseError.Message;
    EXPECT_FLOAT_EQ(loaded.BaseColorFactor.Y, 0.45f);
    EXPECT_FLOAT_EQ(loaded.RoughnessFactor, 0.7f);
    EXPECT_FLOAT_EQ(loaded.MetallicFactor, 0.0f);

    std::error_code ec;
    std::filesystem::remove(path, ec);
}

TEST(MaterialWriter, SaveFailsCleanlyOnUnwritablePath)
{
    std::string error;
    EXPECT_FALSE(SaveMaterialFile("/nonexistent_dir/x.smat", MaterialDescription{}, &error));
    EXPECT_FALSE(error.empty());
}
