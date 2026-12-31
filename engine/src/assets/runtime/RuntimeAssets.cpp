#include <assets/runtime/RuntimeAssets.h>

#include <assets/probes/ProbeVolumeFormat.h>
#include <assets/runtime/AssetStandIns.h>
#include <assets/runtime/RegisterAssetKind.h>
#include <anatomy/AnatomyData.h>
#include <anim/AnimBehaviorSet.h>
#include <anim/AnimFactSchema.h>
#include <anim/AnimRequestSchema.h>
#include <anim/AnimRigData.h>
#include <anim/AnimSelectorData.h>
#include <anim/AnimBlendOverrides.h>
#include <anim/AnimBlendspaceData.h>
#include <anim/AnimFlowData.h>
#include <anim/AnimSlotMapData.h>
#include <authored/VerbBindingData.h>
#include <logic/EffectReactionProfile.h>
#include <logic/decision/DecisionTactic.h>
#include <logic/graph/LogicGraphDesc.h>
#include <spatial/acoustic/AcousticMaterialsData.h>
#include <spatial/acoustic/AcousticZoneFile.h>
#include <spatial/candidates/CandidateEvaluationData.h>
#include <core/console/OptionsCatalog.h>
#include <core/logging/LoggingProvider.h>
#include <attributes/AttributeDeclarations.h>
#include <abilities/AbilityDefinitionData.h>
#include <abilities/CuePresentationData.h>
#include <audio/MixState.h>
#include <audio/MusicTrack.h>
#include <audio/SoundDefinition.h>
#include <camera/CameraShakeProfile.h>
#include <effects/EffectDefinitionData.h>
#include <equipment/EquipmentLayoutData.h>
#include <inventory/ItemDefinitionData.h>
#include <gameplay_tags/GameplayTagDeclarations.h>
#include <physics/CollisionFile.h>
#include <physics/CollisionProfileDeclarations.h>
#include <physics/VehicleDefinition.h>
#include <input/InputProfileData.h>
#include <movement/MovementProfileData.h>
#include <navigation/NavigationFile.h>
#include <navigation/NavigationPolicyData.h>
#include <pawn/PawnSettings.h>
#include <particles/ParticleEffect.h>
#include <render/PresentationSettings.h>
#include <render/decal_marks/DecalMarkDefinition.h>
#include <view_model/ViewModelDefinition.h>
#include <zone/CookedWorldFile.h>

#include <string_view>
#include <utility>

RuntimeAssets::RuntimeAssets(LoggingProvider& logging,
                             VulkanBufferService& buffers,
                             VulkanImageService& images,
                             VulkanDescriptorCache& descriptors,
                             VulkanSamplerCache& samplers,
                             const ComponentSerializerRegistry& sceneSerializers)
    : RuntimeAssets(logging, sceneSerializers,
                    std::make_unique<TextureCache>(logging, images, descriptors, samplers),
                    std::make_unique<StaticMeshCache>(logging, GpuBuffers{ &buffers }),
                    std::make_unique<SkinnedMeshCache>(logging, GpuBuffers{ &buffers }),
                    nullptr, nullptr, std::make_unique<AudioClipCache>(logging))
{
}

RuntimeAssets::RuntimeAssets(LoggingProvider& logging,
                             const ComponentSerializerRegistry& sceneSerializers)
    : RuntimeAssets(logging, sceneSerializers, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr)
{
}

RuntimeAssets::RuntimeAssets(LoggingProvider& logging,
                             const ComponentSerializerRegistry& sceneSerializers,
                             ReferenceOnly)
    : RuntimeAssets(logging, sceneSerializers, nullptr, nullptr, nullptr,
                    std::make_unique<StaticMeshReferenceStore>(),
                    std::make_unique<SkinnedMeshReferenceStore>(),
                    std::make_unique<AudioClipCache>(logging))
{
}

RuntimeAssets::RuntimeAssets(LoggingProvider& logging,
                             const ComponentSerializerRegistry& sceneSerializers,
                             std::unique_ptr<TextureCache> textures,
                             std::unique_ptr<StaticMeshCache> staticMeshes,
                             std::unique_ptr<SkinnedMeshCache> skinnedMeshes,
                             std::unique_ptr<StaticMeshReferenceStore> staticMeshReferences,
                             std::unique_ptr<SkinnedMeshReferenceStore> skinnedMeshReferences,
                             std::unique_ptr<AudioClipCache> audioClips)
    : Logging(logging)
    , Registry(logging)
    , Textures(std::move(textures))
    , MaterialSets(&Materials)
    , StaticMeshes(std::move(staticMeshes))
    , SkinnedMeshes(std::move(skinnedMeshes))
    , StaticMeshReferences(std::move(staticMeshReferences))
    , SkinnedMeshReferences(std::move(skinnedMeshReferences))
    , AudioClips(std::move(audioClips))
    , CompressedClips(AudioClips != nullptr ? std::make_unique<CompressedClipCache>(logging) : nullptr)
    , Scenes(logging)
    , Fonts(logging)
    , UiPackages(logging)
    , StaticMeshLoader(logging, StaticMeshes.get())
    , TextureLoader(logging, Textures.get())
    , MaterialLoader(logging, &Materials, Textures.get())
    , AudioClipLoader(logging, AudioClips.get())
    , CompressedClipLoader(logging, CompressedClips.get())
    , SkeletonLoader(logging, &Skeletons)
    , AnimationClipLoader(logging, &AnimationClips, &Skeletons)
    , SkinnedMeshLoader(logging, SkinnedMeshes.get(), &Skeletons)
    , SceneLoader(logging, &Scenes, &sceneSerializers)
    , DataLoader(logging, &DataTypes, &DataSchemas, &DataAssets)
    , FontLoader(logging, &Fonts)
    , UiPackageLoader(logging, &UiPackages)
    , Assets(logging, Registry)
{
    // Unregistering a subtype with values still resident would leave the
    // cache holding a value nothing can interpret.
    DataTypes.SetResidentQuery([this](std::string_view typeName)
    {
        return DataAssets.HasResidentSubtype(typeName);
    });

    // The engine's own data subtypes. A game module adds its own through
    // the same registry via Game::OnRegisterDataAssetTypes, which is what
    // makes them appear in the prebuilt Data Editor.
    RegisterMovementProfileData(DataTypes, DataSchemas);
    RegisterNavigationPolicyData(DataTypes, DataSchemas);
    RegisterInputProfileData(DataTypes, DataSchemas);
    RegisterVerbBindingData(DataTypes, DataSchemas);
    RegisterAnimRequestSchema(DataTypes, DataSchemas);
    RegisterAnimFactSchema(DataTypes, DataSchemas);
    RegisterAnimRigData(DataTypes, DataSchemas);
    RegisterAnatomyData(DataTypes, DataSchemas);
    RegisterAnimBehaviorSet(DataTypes, DataSchemas);
    RegisterAnimSelectorData(DataTypes, DataSchemas);
    RegisterAnimSlotMapData(DataTypes, DataSchemas);
    RegisterAnimFlowData(DataTypes, DataSchemas);
    RegisterAnimBlendOverrides(DataTypes, DataSchemas);
    RegisterAnimBlendspaceData(DataTypes, DataSchemas);
    RegisterGameplayTagDeclarations(DataTypes, DataSchemas);
    RegisterCollisionProfileDeclarations(DataTypes, DataSchemas);
    RegisterVehicleDefinitionData(DataTypes, DataSchemas);
    RegisterAttributeDeclarations(DataTypes, DataSchemas);
    RegisterEffectDefinitionData(DataTypes, DataSchemas);
    RegisterAbilityDefinitionData(DataTypes, DataSchemas);
    RegisterCuePresentationData(DataTypes, DataSchemas);
    RegisterItemDefinitionData(DataTypes, DataSchemas);
    RegisterEquipmentLayoutData(DataTypes, DataSchemas);
    (void)RegisterDataType<AcousticMaterialsDeclaration>(DataTypes, DataSchemas);
    (void)RegisterDataType<CameraShakeProfile>(DataTypes, DataSchemas);
    (void)RegisterDataType<DecalMarkDefinition>(DataTypes, DataSchemas);
    (void)RegisterDataType<MixState>(DataTypes, DataSchemas);
    (void)RegisterDataType<MusicTrack>(DataTypes, DataSchemas);
    (void)RegisterDataType<SoundDefinition>(DataTypes, DataSchemas);
    RegisterParticleEffectData(DataTypes, DataSchemas);
    (void)RegisterDataType<OptionsCatalog>(DataTypes, DataSchemas);
    (void)RegisterDataType<PresentationSettingsLayer>(DataTypes, DataSchemas);
    (void)RegisterDataType<PawnSettings>(DataTypes, DataSchemas);
    (void)RegisterDataType<ViewModelDefinition>(DataTypes, DataSchemas);
    RegisterCandidateEvaluationData(DataTypes, DataSchemas, CandidateOperations);
    RegisterDecisionTacticData(DataTypes, DataSchemas);
    RegisterLogicGraphData(DataTypes, DataSchemas);
    RegisterEffectReactionProfileData(DataTypes, DataSchemas);

    // A reference store is its own stager and store, so it takes the mesh
    // kind whole; the real loader stages against a cache this composition
    // does not have and is left out rather than registered beside it.
    if (StaticMeshReferences != nullptr)
        RegisterAssetKind(Assets, AssetType::StaticMesh, *StaticMeshReferences, StaticMeshReferences.get());
    else
        RegisterAssetKind(Assets, AssetType::StaticMesh, StaticMeshLoader, StaticMeshes.get());
    if (SkinnedMeshReferences != nullptr)
        RegisterAssetKind(Assets, AssetType::SkinnedMesh, *SkinnedMeshReferences, SkinnedMeshReferences.get());
    else
        RegisterAssetKind(Assets, AssetType::SkinnedMesh, SkinnedMeshLoader, SkinnedMeshes.get());
    RegisterAssetKind(Assets, AssetType::Material, MaterialLoader, &Materials, &MaterialSets,
                      [this](std::string_view path) { return PutStandInMaterial(Materials, Textures.get(), path); });
    RegisterAssetKind(Assets, AssetType::Texture, TextureLoader, Textures.get(), nullptr,
                      [this](std::string_view path) { return PutStandInTexture(*Textures, path); });
    RegisterAssetKind(Assets, AssetType::Audio, AudioClipLoader, AudioClips.get());
    RegisterAssetKind(Assets, AssetType::CompressedAudio, CompressedClipLoader, CompressedClips.get());
    RegisterAssetKind(Assets, AssetType::Skeleton, SkeletonLoader, &Skeletons);
    RegisterAssetKind(Assets, AssetType::AnimationClip, AnimationClipLoader, &AnimationClips);
    RegisterAssetKind(Assets, AssetType::Scene, SceneLoader, &Scenes);
    RegisterAssetKind(Assets, AssetType::Data, DataLoader, &DataAssets);
    // Fonts before packages, matching BuiltinAssetKindRegistry(): a package declares
    // its faces as staging dependencies, and the preloader walks kinds in
    // registration order.
    RegisterAssetKind(Assets, AssetType::Font, FontLoader, &Fonts);
    RegisterAssetKind(Assets, AssetType::UiPackage, UiPackageLoader, &UiPackages);
    RegisterListedAssetKind(Assets, AssetType::Collision,
                            AssetFormatRange::Only(kCollisionFormatVersion, CollisionBackendVersion()));
    RegisterListedAssetKind(Assets, AssetType::ProbeVolume, AssetFormatRange::Only(kProbeFormatVersion));
    RegisterListedAssetKind(Assets, AssetType::Navigation, AssetFormatRange::Only(kNavigationFormatVersion));
    RegisterListedAssetKind(Assets, AssetType::Acoustics, AssetFormatRange::Only(kAcousticFormatVersion));
    RegisterListedAssetKind(Assets, AssetType::World, AssetFormatRange::Only(kCookedWorldFormatVersion));

    if (Textures != nullptr)
    {
        const TextureData black = UnwrittenTargetTexture();
        const TextureHandle handle =
            Textures->CreateFromTextureData({}, black, TextureCache::SamplerForTextureData(black));
        if (handle.IsValid())
        {
            UnwrittenTarget = TextureCacheHandle(Textures.get(), handle, TextureCacheHandle::NoAttachTag{});
            Materials.TargetTextures().SetUnpublishedIndex(Textures->GetBindlessIndex(handle).Value);
        }
    }
}
