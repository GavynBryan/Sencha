#include "CookSession.h"

#include "document/CookGraph.h"
#include "document/DocumentRecook.h"
#include "document/PublishedCook.h"
#include "document/EditorDocument.h"
#include "document/LinkCook.h"
#include "document/WorldCook.h"
#include "document/WorldDocument.h"
#include "project/Project.h"

#include <core/assets/AssetPath.h>
#include <assets/runtime/ContentMount.h>
#include <core/console/CVarRead.h>
#include <core/console/ConsoleRegistry.h>
#include <core/console/ConsoleTypes.h>
#include <core/logging/Logger.h>
#include <core/json/JsonParser.h>
#include <core/logging/LoggingProvider.h>
#include <zone/WorldPartitionIds.h>
#include <zone/WorldPartitionManifest.h>

#include <algorithm>
#include <optional>
#include <span>
#include <array>
#include <unordered_map>
#include <utility>

namespace
{
    // By EditorDocument::Instance.
    using DocumentRevisions = std::unordered_map<std::uint64_t, std::uint64_t>;

    DocumentRevisions RevisionsOf(std::span<const EditorDocument* const> documents)
    {
        DocumentRevisions revisions;
        for (const EditorDocument* document : documents)
            revisions.emplace(document->Instance(), document->Revision());
        return revisions;
    }
}

struct CookSession::SharedState
{
    bool Active = false;
    bool Cancelling = false;
    CookProfile Profile;
    bool ForceRebuild = false;
    std::vector<Unit> Units;
    std::size_t Collected = 0;
    Finished OnFinished;
    std::vector<std::string> OrderedSteps;
    std::vector<Failure> Failures;
    std::string LastError;
    std::shared_ptr<CookControl> Control;
    Record Last;
    // Scenes and worlds cooked since the editor started, each with what its acoustics were made from.
    std::unordered_map<std::string, DocumentRevisions> Published;
    bool Unannounced = false; // published since the serial last moved
    std::uint64_t PublicationSerial = 0;

    void RecordPublished(const std::string& key, const DocumentRevisions& cooked)
    {
        // A profile without the step publishes the acoustics that were there already.
        if (std::ranges::find(OrderedSteps, CookStepIds::Acoustics) != OrderedSteps.end())
            Published.insert_or_assign(key, cooked);
        else
            Published.try_emplace(key);
    }

    void Finish(CookOutcome outcome, std::string error = {})
    {
        Active = false;
        Cancelling = false;
        Units.clear();
        if (std::exchange(Unannounced, false))
            ++PublicationSerial;
        LastError = std::move(error);
        if (const Finished finished = std::exchange(OnFinished, {}))
            finished(outcome);
    }

    void Conclude()
    {
        if (Failures.empty())
            return Finish(CookOutcome::Cooked);
        const Failure& first = Failures.front();
        std::string error = Units.size() > 1 ? first.Unit + ": " + first.Reason : first.Reason;
        if (Failures.size() > 1)
            error += " (and " + std::to_string(Failures.size() - 1) + " more)";
        Finish(CookOutcome::Failed, std::move(error));
    }
};

namespace
{
    // Every scene a world cook published, mounted as a level cook's is.
    void MountWorldCook(const std::filesystem::path& assetsRoot, RuntimeAssets& assets,
                        const std::filesystem::path& manifestPath)
    {
        const std::optional<JsonValue> json = JsonParseFile(manifestPath);
        const std::optional<WorldPartitionManifest> manifest =
            json ? ReadWorldPartitionManifest(*json, nullptr) : std::nullopt;
        if (!manifest)
            return;
        const ContentRootPaths root = ResolveContentRoot(assetsRoot);
        if (!manifest->CookedWorldSceneRef.empty())
            MountCookedScene(root, assets, assetsRoot / manifest->CookedWorldSceneRef);
        for (const ZoneHeader& zone : manifest->Zones)
            if (!zone.CookedSceneRef.empty())
                MountCookedScene(root, assets, assetsRoot / zone.CookedSceneRef);
    }

    LightingCookParams ReadLightingParams(const ConsoleRegistry& console)
    {
        const auto read = [&console](const char* name, double fallback) {
            return ReadCVarDouble(&console, name, fallback);
        };
        LightingCookParams params;
        params.Shading.DiffuseWrap = static_cast<float>(
            read("render.style.diffuse_wrap", params.Shading.DiffuseWrap));
        params.LuxelSize = static_cast<float>(
            read("editor.cook.lightmap_luxel", params.LuxelSize));
        params.MaxAtlasSize = static_cast<std::uint32_t>(
            read("editor.cook.lightmap_max_size", params.MaxAtlasSize));
        params.ConeDegrees = static_cast<float>(
            read("editor.cook.lightmap_cone", params.ConeDegrees));
        params.Probe.BounceAlbedo = static_cast<float>(
            read("editor.cook.probe_albedo", params.Probe.BounceAlbedo));
        params.Probe.SkyColor = Vec3d(
            static_cast<float>(read("render.ambient.sky_r", 0.10)),
            static_cast<float>(read("render.ambient.sky_g", 0.12)),
            static_cast<float>(read("render.ambient.sky_b", 0.15)));
        params.Probe.GroundColor = Vec3d(
            static_cast<float>(read("render.ambient.ground_r", 0.04)),
            static_cast<float>(read("render.ambient.ground_g", 0.03)),
            static_cast<float>(read("render.ambient.ground_b", 0.02)));
        params.Ao.Enabled = read("editor.cook.ao_enabled", params.Ao.Enabled ? 1.0 : 0.0) != 0.0;
        params.Ao.MaxDistance = static_cast<float>(
            read("editor.cook.ao_radius", params.Ao.MaxDistance));
        params.Ao.RayCount = static_cast<std::uint32_t>(
            read("editor.cook.ao_rays", params.Ao.RayCount));
        return params;
    }

    bool WorldHoldsScene(const WorldDocument& world, const std::filesystem::path& scene)
    {
        const auto same = [&](std::string_view sceneRef) {
            std::error_code ec;
            return !sceneRef.empty() && std::filesystem::equivalent(world.ResolveScenePath(sceneRef), scene, ec);
        };
        return same(world.Manifest().WorldSceneRef)
            || std::ranges::any_of(world.Manifest().Zones, [&](const ZoneHeader& zone) { return same(zone.SceneRef); });
    }
}

CookSession::CookSession(LoggingProvider& logging, ConsoleRegistry& console, AsyncTaskQueue& tasks,
                         WorldDocument& world, ProjectDescriptor* project, RuntimeAssets* assets)
    : Logging(logging)
    , Console(console)
    , Tasks(tasks)
    , World_(world)
    , Project_(project)
    , Assets_(assets)
    , State(std::make_shared<SharedState>())
{
}

CookSession::~CookSession()
{
    State->OnFinished = {};
    Cancel();
}

double CookSession::CellSize() const
{
    return ReadCVarDouble(&Console, "editor.cook.cell_size", 16.0);
}

bool CookSession::Refuse(std::string error)
{
    Logging.GetLogger<CookSession>().Error("cook: {}", error);
    State->LastError = std::move(error);
    return false;
}

bool CookSession::CanStart()
{
    if (State->Active)
    {
        Logging.GetLogger<CookSession>().Warn("cook: another cook is already active");
        return false;
    }
    if (Project_ == nullptr || Assets_ == nullptr)
        return Refuse("no project or asset system is open");
    return true;
}

CookSession::Work CookSession::CollectScene(const EditorDocument& document, std::string levelName,
                                            std::string sourceRel, const DocumentCookOptions& options,
                                            std::string& error)
{
    if (SceneObserver)
        SceneObserver(document);
    const std::filesystem::path assetsRoot = Project_->AssetsRoot();
    std::optional<DocumentCookInput> input = CollectLevelCookInput(
        document, assetsRoot, CellSize(), Logging, Assets_, ReadLightingParams(Console), options, &error);
    if (!input.has_value())
        return {};
    auto inputBox = std::make_shared<std::optional<DocumentCookInput>>(std::move(*input));
    return [inputBox, revisions = RevisionsOf(std::array{ &document }), levelName = std::move(levelName),
            sourceRel = std::move(sourceRel), assetsRoot,
            assets = Assets_, &logging = Logging]() -> Publish {
        DocumentCookInput value = std::move(inputBox->value());
        inputBox->reset();
        auto result = std::make_shared<DocumentCookResult>(
            ExecuteDocumentCook(std::move(value), levelName, sourceRel, assetsRoot, logging));
        return [result, revisions, assetsRoot, assets](SharedState& state) {
            if (!result->Success)
                return result->Error;
            // What the cook wrote resolves in this editor from now on: the
            // compiled view reads the new cells, not the startup scan's.
            MountStandaloneCook(ResolveContentRoot(assetsRoot), *assets, *result);
            state.RecordPublished(result->CookedScenePath.generic_string(), revisions);
            state.Last = Record{
                .CookedScenePath = result->CookedScenePath,
                .ContentRoot = assetsRoot,
                .ContentHash = result->ContentHash,
                .Serial = state.Last.Serial + 1,
                .ProbeVolumeCount = static_cast<std::uint32_t>(result->ProbeVolumeCount),
                .ProbeCount = static_cast<std::uint32_t>(result->ProbeCount),
                .ProfileId = result->ProfileId,
                .ReusedSteps = result->ReusedSteps,
                .CacheHit = result->CacheHit,
            };
            return std::string{};
        };
    };
}

CookSession::Work CookSession::CollectWorld(WorldDocument& world, const DocumentCookOptions& options,
                                            std::string& error)
{
    const std::filesystem::path assetsRoot = Project_->AssetsRoot();
    std::optional<WorldCookInput> input = CollectWorldCookInput(
        world, assetsRoot, CellSize(), Logging, Assets_, ReadLightingParams(Console), options, &error);
    if (!input.has_value())
        return {};
    auto inputBox = std::make_shared<std::optional<WorldCookInput>>(std::move(*input));
    const std::string stem = std::filesystem::path(std::string(world.WorldPath())).stem().string();
    return [inputBox, revisions = RevisionsOf(world.OpenDocuments()), stem, assetsRoot, assets = Assets_,
            &logging = Logging]() -> Publish {
        WorldCookInput value = std::move(inputBox->value());
        inputBox->reset();
        auto result = std::make_shared<WorldCookResult>(ExecuteWorldCook(std::move(value), assetsRoot, logging));
        return [result, revisions, stem, assetsRoot, assets](SharedState& state) {
            if (!result->Success)
                return result->Error;
            MountWorldCook(assetsRoot, *assets, result->CookedManifestPath);
            state.RecordPublished(stem, revisions);
            return std::string{};
        };
    };
}

CookSession::Unit CookSession::SceneUnit(std::string_view assetPath, bool skipAbstract)
{
    const std::string relative(ContentRelativePath(assetPath));
    return { relative, [this, relative, skipAbstract](const DocumentCookOptions& options, std::string& error) -> Work {
                EditorDocument document(Logging);
                if (!LoadDocumentForCook(document, Project_->AssetsRoot() / relative, Project_->ContentRootPaths(),
                                         Assets_, &error))
                    return {};
                if (skipAbstract && document.IsAbstract())
                    return {};
                const std::string name = StandaloneCookName(document);
                return CollectScene(document, name, DocumentCookSource(document, name), options, error);
            } };
}

bool CookSession::HoldsSavedWorld(const std::filesystem::path& file) const
{
    std::error_code ec;
    return World_.IsWorld() && !World_.IsDirty() && !World_.IsExternallyModified()
        && std::filesystem::equivalent(std::filesystem::path(std::string(World_.WorldPath())), file, ec);
}

std::shared_ptr<WorldDocument> CookSession::ReadWorld(const std::filesystem::path& file, std::string& error)
{
    auto world = std::make_shared<WorldDocument>(Logging, WorldDocument::UserState::Ignored);
    world->SetContentRoots(Project_->ContentRootPaths());
    world->SetAssetEnvironment(*Assets_);
    if (world->LoadWorld(file.string()))
        return world;
    error = "could not read the world '" + file.generic_string() + "'";
    return nullptr;
}

CookSession::Unit CookSession::WorldUnit(std::filesystem::path file, std::shared_ptr<WorldDocument> read)
{
    std::string name = (read != nullptr ? *read : World_).Manifest().Name;
    return { std::move(name),
             [this, file = std::move(file), read = std::move(read)](const DocumentCookOptions& options,
                                                                    std::string& error) mutable -> Work {
                 if (HoldsSavedWorld(file))
                     return CollectWorld(World_, options, error);
                 if (read == nullptr && (read = ReadWorld(file, error)) == nullptr)
                     return {};
                 return CollectWorld(*read, options, error);
             } };
}

std::vector<CookSession::Unit> CookSession::ListUnits(const CookList& list, std::shared_ptr<WorldDocument> read)
{
    const WorldDocument* world = read != nullptr ? read.get() : list.World.empty() ? nullptr : &World_;
    std::vector<Unit> units;
    for (const std::string& scene : list.Scenes)
        if (world == nullptr || !WorldHoldsScene(*world, Project_->AssetsRoot() / ContentRelativePath(scene)))
            units.push_back(SceneUnit(scene, /*skipAbstract*/ true));
    if (!list.Level.empty())
        units.push_back(SceneUnit(list.Level, /*skipAbstract*/ false));
    if (world != nullptr)
        units.push_back(WorldUnit(list.World, std::move(read)));
    return units;
}

bool CookSession::Run(const CookProfile& profile, bool forceRebuild, std::vector<Unit> units, Finished finished)
{
    const ResolvedCookGraph graph = ResolveDocumentCookGraph(profile);
    if (!graph.Valid)
        return Refuse("invalid profile '" + profile.Name + "': " + graph.Error);

    State->Active = true;
    State->Cancelling = false;
    State->Profile = profile;
    State->ForceRebuild = forceRebuild;
    State->OrderedSteps = graph.OrderedSteps;
    State->LastError.clear();
    State->Failures.clear();
    State->Units = std::move(units);
    State->Collected = 0;
    State->OnFinished = std::move(finished);
    CollectNext();
    return true;
}

void CookSession::Fail(const std::string& unit, std::string reason)
{
    Logging.GetLogger<CookSession>().Error("cook: {}{}", State->Units.size() > 1 ? unit + ": " : std::string{},
                                           reason);
    State->Failures.push_back({ .Unit = unit, .Reason = std::move(reason) });
}

void CookSession::CollectNext()
{
    std::string name;
    Work work;
    while (!work && State->Collected < State->Units.size())
    {
        const Unit& unit = State->Units[State->Collected++];
        State->Control = std::make_shared<CookControl>();
        std::string error;
        work = unit.Collect(
            { .Profile = &State->Profile, .ForceRebuild = State->ForceRebuild, .Control = State->Control }, error);
        if (!error.empty())
            Fail(unit.Name, std::move(error));
        name = unit.Name;
    }
    if (!work)
        return State->Conclude();

    // A cook can outlive the session that started it, and the project whose
    // assets it would mount; its result then goes nowhere.
    const std::weak_ptr<SharedState> session = State;
    Task = Tasks.Submit<Publish>(std::move(work), [this, session, name](Publish publish) {
        const std::shared_ptr<SharedState> state = session.lock();
        if (state == nullptr)
            return;
        std::string failure = publish(*state);
        state->Unannounced |= failure.empty();
        if (state->Cancelling)
            return state->Finish(CookOutcome::Cancelled);
        if (!failure.empty())
            Fail(name, std::move(failure));
        CollectNext();
    });
}

bool CookSession::Start(const CookProfile& profile, bool forceRebuild, std::string levelName)
{
    if (!CanStart())
        return false;
    if (std::string gateError; !SaveSources(gateError))
        return Refuse(std::move(gateError));

    std::vector<Unit> units;
    if (World_.IsWorld())
    {
        if (World_.IsDirty() && (!World_.HasSaveTarget() || !World_.SaveWorld()))
            return Refuse("save the world before cooking");
        units.push_back({ World_.Manifest().Name, [this](const DocumentCookOptions& options, std::string& error) {
                             return CollectWorld(World_, options, error);
                         } });
    }
    else
    {
        // Same rule as world mode above: the cook must be a function of what is
        // on disk, so unsaved authoring edits reach the file before they reach a
        // cooked artifact.
        EditorDocument& focus = World_.FocusDocument();
        if (focus.IsDirty() && (!focus.HasFilePath() || !focus.Save()))
            return Refuse("save the level before cooking");
        if (levelName.empty())
            levelName = StandaloneCookName(focus);
        units.push_back({ levelName, [this, levelName](const DocumentCookOptions& options, std::string& error) {
                             const EditorDocument& document = World_.FocusDocument();
                             return CollectScene(document, levelName, DocumentCookSource(document, levelName),
                                                 options, error);
                         } });
    }
    // A run of one unit is over before Run returns when that unit is.
    return Run(profile, forceRebuild, std::move(units), {}) && (State->Active || State->LastError.empty());
}

bool CookSession::StartList(const CookList& list, std::string_view profileId, Finished finished)
{
    if (!CanStart())
        return false;
    const std::optional<CookProfile> profile = FindProfile(profileId);
    if (!profile)
        return Refuse("unknown cook profile '" + std::string(profileId) + "'");

    std::shared_ptr<WorldDocument> read;
    if (!list.World.empty() && !HoldsSavedWorld(list.World))
    {
        std::string error;
        if ((read = ReadWorld(list.World, error)) == nullptr)
            return Refuse(std::move(error));
    }
    return Run(*profile, /*forceRebuild*/ false, ListUnits(list, std::move(read)), std::move(finished));
}

bool CookSession::SaveSources(std::string& error)
{
    return !SaveGate || SaveGate(error);
}

bool CookSession::StartById(std::string_view profileId,
                            bool forceRebuild,
                            std::string levelName)
{
    const std::optional<CookProfile> profile = FindProfile(profileId);
    if (!profile)
        return Refuse("unknown cook profile '" + std::string(profileId) + "'");
    return Start(*profile, forceRebuild, std::move(levelName));
}

std::optional<CookProfile> CookSession::FindProfile(std::string_view profileId) const
{
    const std::vector<CookProfile> profiles = AvailableProfiles();
    const auto found = std::ranges::find_if(profiles, [profileId](const CookProfile& profile) {
        return profile.Id == profileId || profile.Name == profileId;
    });
    return found != profiles.end() ? std::optional(*found) : std::nullopt;
}

std::vector<CookProfile> CookSession::AvailableProfiles() const
{
    if (Project_ == nullptr)
        return ResolveCookProfiles({});
    return ResolveCookProfiles(Project_->CookProfiles);
}

void CookSession::RecookDependents(std::span<const std::string> savedSources)
{
    if (Project_ == nullptr || savedSources.empty())
        return;
    if (IsActive())
    {
        Logging.GetLogger<CookSession>().Warn(
            "cook: a cook is running; dependents of the saved scenes are not recooked");
        return;
    }
    (void)RecookComposedDependents(savedSources, Project_->ContentRootPaths(), Project_->AssetsRoot(), CellSize(),
                                   Logging, Assets_, ReadLightingParams(Console));
}

void CookSession::Cancel()
{
    if (!State->Active)
        return;
    State->Cancelling = true;
    if (State->Control != nullptr)
        State->Control->RequestCancel();
    if (Task.IsValid() && Tasks.Cancel(Task))
        State->Finish(CookOutcome::Cancelled);
}

bool CookSession::IsActive() const
{
    return State->Active;
}

CookSession::Status CookSession::GetStatus() const
{
    Status status;
    status.Active = State->Active;
    status.Cancelling = State->Cancelling;
    status.ProfileName = State->Profile.Name;
    status.LastError = State->LastError;
    if (State->Active && State->Units.size() > 1 && State->Collected > 0)
    {
        status.UnitName = State->Units[State->Collected - 1].Name;
        status.UnitNumber = static_cast<std::uint32_t>(State->Collected);
        status.UnitCount = static_cast<std::uint32_t>(State->Units.size());
    }
    if (State->Control != nullptr)
    {
        status.CompletedSteps = State->Control->CompletedSteps.load();
        status.TotalSteps = State->Control->TotalSteps.load();
        const std::uint32_t current = State->Control->CurrentStep.load();
        if (current < State->OrderedSteps.size())
            status.StepName = State->OrderedSteps[current];
    }
    return status;
}

std::span<const CookSession::Failure> CookSession::Failures() const
{
    return State->Failures;
}

const CookSession::Record* CookSession::LastRecord() const
{
    return State->Last.Serial != 0 ? &State->Last : nullptr;
}

const std::optional<CookSession::Publication>& CookSession::FocusPublication()
{
    const EditorDocument& focus = World_.FocusDocument();
    std::string key = std::to_string(State->PublicationSerial) + '|' + std::to_string(focus.Instance()) + '|';
    if (World_.IsWorld())
        key += std::string(World_.WorldPath()) + '|'
            + (World_.IsWorldSceneFocused() ? std::string("world scene") : ZoneIdToString(World_.FocusZone()));
    else if (Project_ != nullptr)
        key += StandaloneCookScenePath(Project_->AssetsRoot(), focus).generic_string();
    if (key == FocusPublishedKey)
        return FocusPublished;
    FocusPublishedKey = std::move(key);
    FocusPublished.reset();
    if (Project_ == nullptr)
        return FocusPublished;

    const std::filesystem::path assetsRoot = Project_->AssetsRoot();
    Publication found;
    found.ContentRoot = assetsRoot;
    std::string publishedKey;
    if (World_.IsWorld())
    {
        publishedKey = std::filesystem::path(std::string(World_.WorldPath())).stem().string();
        found.Scene = WorldCookScenePath(assetsRoot, publishedKey,
                                         World_.IsWorldSceneFocused() ? std::nullopt
                                                                      : std::optional<ZoneId>(World_.FocusZone()));
    }
    else
    {
        found.Scene = StandaloneCookScenePath(assetsRoot, focus);
        publishedKey = found.Scene.generic_string();
    }
    if (const auto cooked = State->Published.find(publishedKey); cooked != State->Published.end())
    {
        found.ThisSession = true;
        if (const auto read = cooked->second.find(focus.Instance()); read != cooked->second.end())
            found.AcousticsRevision = read->second;
    }
    std::error_code ec;
    if (!found.Scene.empty() && std::filesystem::is_regular_file(found.Scene, ec))
        FocusPublished = std::move(found);
    return FocusPublished;
}

std::uint64_t CookSession::PublicationSerial() const
{
    return State->PublicationSerial;
}

void CookSession::RegisterCommands(ConsoleRegistry& registry, std::string_view commandOwner)
{
    registry.RegisterCVar({
        .Name = "editor.cook.cell_size",
        .Owner = "editor",
        .Type = CVarType::Double,
        .DefaultValue = 16.0,
        .CurrentValue = 16.0,
        .Flags = CVarFlags::Archive,
        .Help = "World-space grid size used to cluster level geometry into cells.",
        .Source = { "editor" },
        .Min = 0.0,
    });

    const auto registerBakeDouble = [&registry](const char* name, double defaultValue,
                                                const char* help, double min, double max)
    {
        registry.RegisterCVar({
            .Name = name,
            .Owner = "editor",
            .Type = CVarType::Double,
            .DefaultValue = defaultValue,
            .CurrentValue = defaultValue,
            .Flags = CVarFlags::Archive,
            .Help = help,
            .Source = { "editor" },
            .Min = min,
            .Max = max,
        });
    };
    registerBakeDouble("editor.cook.lightmap_luxel", 0.25,
                       "World units per lightmap texel. Smaller values are finer.",
                       0.05, 4.0);
    registerBakeDouble("editor.cook.lightmap_max_size", 2048.0,
                       "Maximum lightmap atlas dimension.", 128.0, 4096.0);
    registerBakeDouble("editor.cook.lightmap_cone", 45.0,
                       "Lightmap chart normal-cone split limit in degrees.", 5.0, 90.0);
    registerBakeDouble("editor.cook.probe_albedo", 0.35,
                       "Surface reflectance used by the irradiance-probe bounce.", 0.0, 1.0);
    registerBakeDouble("editor.cook.ao_enabled", 1.0,
                       "Whether ambient occlusion is included in lighting cooks.", 0.0, 1.0);
    registerBakeDouble("editor.cook.ao_radius", 1.0,
                       "Ambient-occlusion contact reach in world units.", 0.1, 8.0);
    registerBakeDouble("editor.cook.ao_rays", 64.0,
                       "Ambient-occlusion hemisphere samples per texel.", 8.0, 512.0);

    ConsoleCommandMetadata cook;
    cook.Name = "cook";
    cook.Owner = std::string(commandOwner);
    cook.Usage = "cook [--rebuild] [profile-id] [level-name]";
    cook.Help = "Start an incremental cook with a named profile. The profile defaults to full.";
    cook.Callback = [this](ConsoleExecutionContext&, std::span<const std::string> args)
    {
        ConsoleResult result;
        bool rebuild = false;
        std::size_t index = 0;
        if (index < args.size() && args[index] == "--rebuild")
        {
            rebuild = true;
            ++index;
        }
        if (index < args.size() && args[index] == "cancel")
        {
            Cancel();
            result.Info("cook cancellation requested");
            return result;
        }
        std::string profile = "full";
        std::string name;
        if (index < args.size())
        {
            const std::string& candidate = args[index];
            const std::vector<CookProfile> profiles = AvailableProfiles();
            const bool isProfile = std::ranges::any_of(
                profiles, [&candidate](const CookProfile& value)
                { return value.Id == candidate || value.Name == candidate; });
            if (isProfile)
            {
                profile = candidate;
                ++index;
            }
            else
            {
                name = candidate;
                ++index;
            }
        }
        if (index < args.size())
            name = args[index];
        if (!StartById(profile, rebuild, name))
            result.Error(State->LastError.empty() ? "cook failed" : State->LastError);
        else
            result.Info("started " + profile + " cook");
        return result;
    };
    registry.RegisterCommand(std::move(cook));
}
