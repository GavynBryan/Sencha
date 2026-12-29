#include "app/ProjectSession.h"

#include "cook/CookedLeftovers.h"
#include "document/LevelConventions.h"

#include "project/AssetAdoption.h"
#include "project/ProjectContentMount.h"
#include "project/ProjectFileSteps.h"
#include "ui/MaterialThumbnailCache.h"
#include "resources/EditorResources.h"
#include "vocabulary/TagDeclarations.h"

#include <app/Engine.h>
#include <core/logging/LoggingProvider.h>
#include <app/Game.h>
#include <app/GameDataAssets.h>
#include <app/RuntimeContent.h>
#include <assets/cook/ContentImporters.h>
#include <assets/runtime/ContentRoot.h>
#include <assets/runtime/EngineContentRoot.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/console/ConsoleService.h>
#include <graphics/vulkan/GraphicsServices.h>
#include <render/EngineMaterialShaders.h>
#include <ui/UiService.h>

#include <chrono>
#include <cstdlib>
#include <utility>

ProjectSession::ProjectSession(Engine& engine, std::optional<std::string> projectPath)
    : Host(engine)
    , Importers(&engine.Jobs())
    , WatchedSources(engine.Logging(), &engine.Jobs(), engine.Tasks(), engine.Content().Assets().Assets,
                     engine.Content().Assets().Registry)
    , DataDocumentFiles(engine.Content().Assets(), Journal)
    , ContentNames(engine.Content().Assets(),
                   [this](VocabularyCatalog& names) {
                       if (!GameModule.IsValid())
                           return;
                       names.InstallModuleVocabulary(*GameModule.Instance);
                       for (const std::string& refusal : names.Errors())
                           Host.Logging().GetLogger<ProjectSession>().Warn("vocabulary: {}", refusal);
                   })
    , SavedNames(Journal.SubscribeReport([this](const DocumentSaveResult*) { ContentNames.Forget(); }))
{
    Logger& log = engine.Logging().GetLogger<ProjectSession>();
    std::string modulePath;
    if (projectPath)
    {
        ProjectDescriptor descriptor;
        std::string error;
        if (ProjectDescriptor::Load(*projectPath, descriptor, &error))
        {
            Descriptor = std::move(descriptor);
            modulePath = Descriptor->GameModulePath;
            log.Info("opened project '{}' ({})", Descriptor->Name, *projectPath);
        }
        else
        {
            log.Error("failed to open project '{}': {}", *projectPath, error);
        }
    }
    else if (const char* envPath = std::getenv("SENCHA_GAME_MODULE"); envPath != nullptr && envPath[0] != '\0')
    {
        modulePath = envPath;
    }

    // The editor's own data asset types and the module's, before the content
    // that holds them is scanned.
    RegisterLevelConventionsData(Assets().DataTypes, Assets().DataSchemas);
    LoadModule(modulePath);
    DataDocumentFiles.SetQueries([this] { return &ContentNames.Names().Queries(); });
    MountContent();
    if (!Descriptor)
        return;
    MaterialList.Rescan(Descriptor->ContentRoots);
    FileSteps = std::make_unique<ProjectFileSteps>(
        Descriptor->ContentFolders(), Journal,
        ProjectFileHooks{
            .IsAsset = [this](const ProjectFile& file) { return IsAsset(file); },
            .Changed = [this](const ProjectFileChange& change) { FileChanged(change); },
        });
    Tags = std::make_unique<TagDeclarations>(ContentNames, DataDocumentFiles, FileSteps.get());
    DataDocumentFiles.SetTags(Tags.get());
}

ProjectSession::~ProjectSession()
{
    if (ListedContent)
        ListedContent->Update();
    DataDocumentFiles.SetQueries({});
    DataDocumentFiles.SetTags(nullptr);
    if (!GameModule.IsValid())
        return;
    // Declared by the module about to go.
    ContentNames.Forget();
    DataDocumentFiles.LetGoOfAssets();
    (void)UnregisterGameDataAssets(Assets(), Host.Logging().GetLogger<ProjectSession>());
    Host.MaterialShaders() = MaterialShaderCatalog{};
    RegisterEngineMaterialShaders(Host.MaterialShaders());
    ModuleSerializers.TakeBack();
    ModuleLoader.Unload(GameModule);
}

void ProjectSession::Update()
{
    if (WatchedSources.Poll(std::chrono::steady_clock::now()) != 0)
        ContentNames.Forget();
    if (ListedContent)
        ListedContent->Update();
    UpdatePictures();
}

void ProjectSession::UpdatePictures()
{
    if (MaterialPictures == nullptr)
    {
        UiService* ui = Host.TryUi();
        GraphicsServices* graphics = Host.TryGraphics();
        if (ui == nullptr || !ui->IsReady() || graphics == nullptr)
            return;
        MaterialThumbnailCache::RegisterBudget(Host.Console().Registry());
        RuntimeAssets& assets = Assets();
        MaterialPictures = std::make_unique<MaterialThumbnailCache>(assets.Assets, *assets.Textures, assets.Registry,
                                                                    ui, &graphics->MainRenderer.GetUiTextures(),
                                                                    "picture:");
        MaterialPictureFiles = PictureSources.Provide(".smat", *MaterialPictures);
        TexturePictureFiles = PictureSources.Provide(".png", *MaterialPictures);
    }
    MaterialPictures->UpdateFrame(Host);
}

bool ProjectSession::IsAsset(const ProjectFile& file) const
{
    return IsAssetFile(file, Assets().Assets.Kinds(), Importers.Registry());
}

void ProjectSession::FileChanged(const ProjectFileChange& change)
{
    MountProjectFileChange(change, Assets(), Importers.Registry(), Host.Logging());
    if (Descriptor)
        MaterialList.Rescan(Descriptor->ContentRoots);
    PictureSources.Forget();
    ContentNames.Forget();
}

RuntimeAssets& ProjectSession::Assets() const
{
    return Host.Content().Assets();
}

void ProjectSession::LoadModule(const std::string& modulePath)
{
    if (modulePath.empty())
        return;
    Logger& log = Host.Logging().GetLogger<ProjectSession>();
    std::string error;
    GameModule = ModuleLoader.Load(modulePath, &error);
    if (!GameModule.IsValid())
    {
        log.Error("failed to load game module '{}': {}", modulePath, error);
        ModuleFailure = std::move(error);
        return;
    }
    // Workspaces borrow the module's registrations and never run its game, but
    // a data asset type may still reach the engine it was written against.
    GameModule.Instance->AttachEngine(Host);
    // What the engine loads names the game's components too: a prefab that data spawns.
    ModuleSerializers = LendModuleSerializers(*GameModule.Instance, Host.SceneSerializers());
    RegisterGameDataAssets(*GameModule.Instance, Assets());
    GameModule.Instance->OnRegisterMaterialShaders(Host.MaterialShaders());
    for (const std::string& refusal : Host.MaterialShaders().Refusals())
        log.Warn("{}", refusal);
    log.Info("loaded game module '{}'", modulePath);
}

void ProjectSession::MountContent()
{
    // Into the engine's stack, the one Engine::Ui() resolves packages through
    // and the one the engine already mounted its own content into, so every
    // workspace and the authored UI see each asset once.
    RuntimeAssets& assets = Assets();
    // The engine mounted its own as it was last cooked, which a folder being edited may be past.
    if (!IsPackageFile(EngineContentRoot()))
        MountEngineContent(assets, Host.Logging(), &Host.Jobs());
    if (Descriptor)
    {
        // Before the mount, which lists each file under the id it states.
        const std::vector<std::filesystem::path> roots = Descriptor->ContentFolders();
        Adopted = AdoptAssetIds(roots, [this](const ProjectFile& file) { return IsAsset(file); }, AdoptionFailures);
        CookedFoldersInUse = ClearAndHoldCookedFolders(roots, Host.Logging().GetLogger<ProjectSession>());
        (void)MountProjectContent(*Descriptor, assets, Host.Logging(), &Host.Jobs());
    }
#ifdef SENCHA_ENABLE_UI
    MountEditorContent(assets, Host.Logging(), &Host.Jobs());
#endif
    if (Descriptor)
        ListedContent.emplace(assets.Registry, Descriptor->ContentFolders(), Host.Logging());
    WatchSources();
}

void ProjectSession::WatchSources()
{
    // Every root in the stack, the engine's own included, for every authored
    // source a workspace shows live: materials and their textures, data, and
    // the documents, stylesheets and fonts of authored UI.
    // A changed source an open document holds its own version of stays out of
    // the stack: the document pushed its working version there.
    WatchedSources.SetReloadFilter([this](const std::filesystem::path& file) {
        return Journal.FileChangedOnDisk(file) != ExternalChange::Held;
    });
    WatchedSources.SetHeldFilter([this](const std::filesystem::path& file) { return Journal.HoldsFile(file); });
    const std::vector<std::string> extensions{ ".smat", ".sdata", ".png", ".meta", ".rml", ".rcss", ".ttf", ".otf" };
    for (const std::filesystem::path& root : Host.Content().LooseRoots())
        WatchedSources.AddRoot(root.string(), extensions);
    if (Descriptor)
        for (const std::filesystem::path& root : Descriptor->ContentFolders())
            WatchedSources.AddRoot(root.string(), extensions);
#ifdef SENCHA_ENABLE_UI
    if (const std::filesystem::path ui = EditorUiRoot(); !IsPackageFile(ui))
        WatchedSources.AddRoot(ui.string(), extensions);
#endif
}
