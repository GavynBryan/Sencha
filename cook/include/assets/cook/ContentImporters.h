#pragma once

#include <assets/cook/AssetImporter.h>
#include <assets/cook/AudioCook.h>
#include <assets/cook/BlendCook.h>
#include <assets/cook/FontCook.h>
#include <assets/cook/MeshCook.h>
#include <assets/cook/TextureCook.h>
#include <assets/cook/UiPackageCook.h>

class JobSystem;

//=============================================================================
// ContentImporterSet
//
// Every source importer the engine ships, owned and registered together.
//
// Every cook that means "everything" uses this, so a new source type is added
// here and nowhere else. A program that loads one kind declares that one importer.
//=============================================================================
class ContentImporterSet
{
public:
    // `jobs` is handed to the importers that can parallelise their own work
    // (texture compression). Null is valid and means single-threaded.
    explicit ContentImporterSet(JobSystem* jobs = nullptr);

    [[nodiscard]] AssetImporterRegistry& Registry() { return Importers; }
    [[nodiscard]] const AssetImporterRegistry& Registry() const { return Importers; }

private:
    PngTextureImporter Texture;
    SvgTextureImporter VectorTexture;
    GltfMeshImporter Gltf;
    BlendMeshImporter Blend;
    FontFaceImporter Font;
    UiPackageImporter UiPackage;
    AudioClipImporter Audio;

    // Declared last: it borrows the importers above, so it must not outlive them.
    AssetImporterRegistry Importers;
};
