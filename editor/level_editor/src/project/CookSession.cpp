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
#include <unordered_set>
#include <utility>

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
    std::string LastError;
    std::shared_ptr<CookControl> Control;
    Record Last;
    std::unordered_set<std::string> Published; // scenes and worlds cooked since the editor started
    bool Unannounced = false; // published since the serial last moved
    std::uint64_t PublicationSerial = 0;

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

    constexpr const char* kCancelled = "cook cancelled";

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

std::filesystem::path CookSession::AssetsRoot() const
{
    return std::filesystem::path(Project_->Directory) / "assets";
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
    const std::filesystem::path assetsRoot = AssetsRoot();
    std::optional<DocumentCookInput> input = CollectLevelCookInput(
        document, assetsRoot, CellSize(), Logging, Assets_, ReadLightingParams(Console), options, &error);
    if (!input.has_value())
        return {};
    auto inputBox = std::make_shared<std::optional<DocumentCookInput>>(std::move(*input));
    return [inputBox, levelName = std::move(levelName), sourceRel = std::move(sourceRel), assetsRoot,
            assets = Assets_]() -> Publish {
        LoggingProvider workerLogging;
        DocumentCookInput value = std::move(inputBox->value());
        inputBox->reset();
        auto result = std::make_shared<DocumentCookResult>(
            ExecuteDocumentCook(std::move(value), levelName, sourceRel, assetsRoot, workerLogging));
        return [result, assetsRoot, assets](SharedState& state) {
            if (!result->Success)
                return result->Error;
            // What the cook wrote resolves in this editor from now on: the
            // compiled view reads the new cells, not the startup scan's.
            MountCookedScene(ResolveContentRoot(assetsRoot), *assets, result->CookedScenePath);
            state.Published.insert(result->CookedScenePath.generic_string());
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
    const std::filesystem::path assetsRoot = AssetsRoot();
    std::optional<WorldCookInput> input = CollectWorldCookInput(
        world, assetsRoot, CellSize(), Logging, Assets_, ReadLightingParams(Console), options, &error);
    if (!input.has_value())
        return {};
    auto inputBox = std::make_shared<std::optional<WorldCookInput>>(std::move(*input));
    const std::string stem = std::filesystem::path(std::string(world.WorldPath())).stem().string();
    return [inputBox, stem, assetsRoot, assets = Assets_]() -> Publish {
        LoggingProvider workerLogging;
        WorldCookInput value = std::move(inputBox->value());
        inputBox->reset();
        auto result = std::make_shared<WorldCookResult>(ExecuteWorldCook(std::move(value), assetsRoot, workerLogging));
        return [result, stem, assetsRoot, assets](SharedState& state) {
            if (!result->Success)
                return result->Error;
            MountWorldCook(assetsRoot, *assets, result->CookedManifestPath);
            state.Published.insert(stem);
            return std::string{};
        };
    };
}

CookSession::Unit CookSession::SceneUnit(std::string_view assetPath, bool skipAbstract)
{
    const std::string relative(ContentRelativePath(assetPath));
    return { relative, [this, relative, skipAbstract](const DocumentCookOptions& options, std::string& error) -> Work {
                const std::filesystem::path assetsRoot = AssetsRoot();
                EditorDocument document(Logging);
                if (!LoadDocumentForCook(document, assetsRoot / relative, assetsRoot, Assets_))
                {
                    error = "it could not be read";
                    return {};
                }
                if (skipAbstract && document.IsAbstract())
                    return {};
                return CollectScene(document, std::filesystem::path(relative).stem().string(), relative, options, error);
            } };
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
    State->Units = std::move(units);
    State->Collected = 0;
    if (!CollectNext())
        return false;
    if (State->Active)
        State->OnFinished = std::move(finished);
    else if (finished)
        finished(CookOutcome::Cooked);
    return true;
}

bool CookSession::CollectNext()
{
    std::string name;
    std::string error;
    Work work;
    while (!work && error.empty() && State->Collected < State->Units.size())
    {
        const Unit& unit = State->Units[State->Collected++];
        State->Control = std::make_shared<CookControl>();
        work = unit.Collect(
            { .Profile = &State->Profile, .ForceRebuild = State->ForceRebuild, .Control = State->Control }, error);
        name = State->Units.size() > 1 ? unit.Name + ": " : std::string{};
    }
    if (!error.empty())
    {
        Logging.GetLogger<CookSession>().Error("cook: {}{}", name, error);
        State->Finish(CookOutcome::Failed, name + error);
        return false;
    }
    if (!work)
    {
        State->Finish(CookOutcome::Cooked);
        return true;
    }

    // A cook can outlive the session that started it, and the project whose
    // assets it would mount; its result then goes nowhere.
    const std::weak_ptr<SharedState> session = State;
    Task = Tasks.Submit<Publish>(std::move(work), [this, session, name](Publish publish) {
        const std::shared_ptr<SharedState> state = session.lock();
        if (state == nullptr)
            return;
        const std::string failure = publish(*state);
        state->Unannounced |= failure.empty();
        if (state->Cancelling)
            return state->Finish(CookOutcome::Cancelled, kCancelled);
        if (!failure.empty())
        {
            Logging.GetLogger<CookSession>().Error("cook: {}{}", name, failure);
            return state->Finish(CookOutcome::Failed, name + failure);
        }
        (void)CollectNext();
    });
    return true;
}

bool CookSession::Start(const CookProfile& profile, bool forceRebuild, std::string levelName)
{
    if (!CanStart())
        return false;
    if (std::string gateError; SaveGate && !SaveGate(gateError))
        return Refuse(std::move(gateError));

    std::vector<Unit> units;
    if (World_.IsWorld())
    {
        if (World_.IsDirty() && (!World_.HasSaveTarget() || !World_.SaveWorld()))
            return Refuse("save the world before cooking");
        units.push_back({ World_.Manifest().Name, [this](const DocumentCookOptions& options, std::string& error) {
                             return CollectWorld(World_, options, error);
                         } });
        return Run(profile, forceRebuild, std::move(units), {});
    }

    // Same rule as world mode above: the cook must be a function of what is on
    // disk, so unsaved authoring edits reach the file before they reach a
    // cooked artifact.
    EditorDocument& focus = World_.FocusDocument();
    if (focus.IsDirty() && (!focus.HasFilePath() || !focus.Save()))
        return Refuse("save the level before cooking");
    if (levelName.empty())
        levelName = StandaloneCookName(focus);
    units.push_back({ levelName, [this, levelName](const DocumentCookOptions& options, std::string& error) {
                         const EditorDocument& document = World_.FocusDocument();
                         return CollectScene(document, levelName, StandaloneCookSource(document, levelName), options,
                                             error);
                     } });
    return Run(profile, forceRebuild, std::move(units), {});
}

bool CookSession::StartList(const CookList& list, std::string_view profileId, Finished finished)
{
    if (!CanStart())
        return false;
    const std::optional<CookProfile> profile = FindProfile(profileId);
    if (!profile)
        return Refuse("unknown cook profile '" + std::string(profileId) + "'");

    std::shared_ptr<WorldDocument> world;
    if (!list.World.empty())
    {
        world = std::make_shared<WorldDocument>(Logging, WorldDocument::UserState::Ignored);
        world->SetContentRoots({ AssetsRoot() });
        world->SetAssetEnvironment(*Assets_);
        if (!world->LoadWorld(list.World.string()))
            return Refuse("could not read the world '" + list.World.generic_string() + "'");
    }
    std::vector<Unit> units;
    for (const std::string& scene : list.Scenes)
        if (world == nullptr || !WorldHoldsScene(*world, AssetsRoot() / ContentRelativePath(scene)))
            units.push_back(SceneUnit(scene, /*skipAbstract*/ true));
    if (!list.Level.empty())
        units.push_back(SceneUnit(list.Level, /*skipAbstract*/ false));
    if (world != nullptr)
        units.push_back({ world->Manifest().Name, [this, world](const DocumentCookOptions& options, std::string& error) {
                             return CollectWorld(*world, options, error);
                         } });
    return Run(*profile, /*forceRebuild*/ false, std::move(units), std::move(finished));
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
    (void)RecookComposedDependents(savedSources, AssetsRoot(), CellSize(), Logging, Assets_,
                                   ReadLightingParams(Console));
}

void CookSession::Cancel()
{
    if (!State->Active)
        return;
    State->Cancelling = true;
    if (State->Control != nullptr)
        State->Control->RequestCancel();
    if (Task.IsValid() && Tasks.Cancel(Task))
        State->Finish(CookOutcome::Cancelled, kCancelled);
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

const CookSession::Record* CookSession::LastRecord() const
{
    return State->Last.Serial != 0 ? &State->Last : nullptr;
}

const std::optional<CookSession::Publication>& CookSession::FocusPublication()
{
    const EditorDocument& focus = World_.FocusDocument();
    std::string key = std::to_string(State->PublicationSerial) + '|';
    if (World_.IsWorld())
        key += std::string(World_.WorldPath()) + '|'
            + (World_.IsWorldSceneFocused() ? std::string("world scene") : ZoneIdToString(World_.FocusZone()));
    else if (Project_ != nullptr)
        key += StandaloneCookScenePath(AssetsRoot(), focus).generic_string();
    if (key == FocusPublishedKey)
        return FocusPublished;
    FocusPublishedKey = std::move(key);
    FocusPublished.reset();
    if (Project_ == nullptr)
        return FocusPublished;

    const std::filesystem::path assetsRoot = AssetsRoot();
    Publication found;
    found.ContentRoot = assetsRoot;
    if (World_.IsWorld())
    {
        const std::string worldStem = std::filesystem::path(std::string(World_.WorldPath())).stem().string();
        found.Scene = WorldCookScenePath(assetsRoot, worldStem,
                                         World_.IsWorldSceneFocused() ? std::nullopt
                                                                      : std::optional<ZoneId>(World_.FocusZone()));
        found.ThisSession = State->Published.contains(worldStem);
    }
    else
    {
        found.Scene = StandaloneCookScenePath(assetsRoot, focus);
        found.ThisSession = State->Published.contains(found.Scene.generic_string());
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
