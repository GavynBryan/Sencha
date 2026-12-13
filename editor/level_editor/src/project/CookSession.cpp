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
#include <app/Engine.h>
#include <assets/runtime/ContentMount.h>
#include <core/console/ConsoleService.h>
#include <core/console/ConsoleTypes.h>
#include <core/logging/Logger.h>
#include <core/json/JsonParser.h>
#include <core/logging/LoggingProvider.h>
#include <zone/WorldPartitionIds.h>
#include <zone/WorldPartitionManifest.h>

#include <algorithm>
#include <optional>
#include <span>
#include <variant>

struct CookSession::SharedState
{
    bool Active = false;
    bool Cancelling = false;
    std::string ProfileName;
    std::vector<std::string> OrderedSteps;
    std::string LastError;
    std::shared_ptr<CookControl> Control;
    Record Last;
    std::string LastWorld;
    std::string LastZone;
    std::uint64_t PublicationSerial = 0;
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

    double ReadDouble(Engine& engine, const char* name, double fallback)
    {
        const CVarMetadata* cvar = engine.Console().Registry().FindCVar(name);
        if (cvar != nullptr && std::holds_alternative<double>(cvar->CurrentValue))
            return std::get<double>(cvar->CurrentValue);
        return fallback;
    }

    LightingCookParams ReadLightingParams(Engine& engine)
    {
        LightingCookParams params;
        params.Shading.DiffuseWrap = static_cast<float>(
            ReadDouble(engine, "render.style.diffuse_wrap", params.Shading.DiffuseWrap));
        params.LuxelSize = static_cast<float>(
            ReadDouble(engine, "editor.cook.lightmap_luxel", params.LuxelSize));
        params.MaxAtlasSize = static_cast<std::uint32_t>(
            ReadDouble(engine, "editor.cook.lightmap_max_size", params.MaxAtlasSize));
        params.ConeDegrees = static_cast<float>(
            ReadDouble(engine, "editor.cook.lightmap_cone", params.ConeDegrees));
        params.Probe.BounceAlbedo = static_cast<float>(
            ReadDouble(engine, "editor.cook.probe_albedo", params.Probe.BounceAlbedo));
        params.Probe.SkyColor = Vec3d(
            static_cast<float>(ReadDouble(engine, "render.ambient.sky_r", 0.10)),
            static_cast<float>(ReadDouble(engine, "render.ambient.sky_g", 0.12)),
            static_cast<float>(ReadDouble(engine, "render.ambient.sky_b", 0.15)));
        params.Probe.GroundColor = Vec3d(
            static_cast<float>(ReadDouble(engine, "render.ambient.ground_r", 0.04)),
            static_cast<float>(ReadDouble(engine, "render.ambient.ground_g", 0.03)),
            static_cast<float>(ReadDouble(engine, "render.ambient.ground_b", 0.02)));
        params.Ao.Enabled = ReadDouble(
            engine, "editor.cook.ao_enabled", params.Ao.Enabled ? 1.0 : 0.0) != 0.0;
        params.Ao.MaxDistance = static_cast<float>(
            ReadDouble(engine, "editor.cook.ao_radius", params.Ao.MaxDistance));
        params.Ao.RayCount = static_cast<std::uint32_t>(
            ReadDouble(engine, "editor.cook.ao_rays", params.Ao.RayCount));
        return params;
    }
}

CookSession::CookSession(Engine& engine, WorldDocument& world,
                         ProjectDescriptor* project, RuntimeAssets* assets)
    : Engine_(engine)
    , World_(world)
    , Project_(project)
    , Assets_(assets)
    , State(std::make_shared<SharedState>())
{
}

CookSession::~CookSession()
{
    Cancel();
}

bool CookSession::Start(const CookProfile& profile,
                        bool forceRebuild,
                        std::string levelName)
{
    Logger& log = Engine_.Logging().GetLogger<CookSession>();
    if (State->Active)
    {
        log.Warn("cook: another cook is already active");
        return false;
    }
    if (std::string gateError; SaveGate && !SaveGate(gateError))
    {
        State->LastError = std::move(gateError);
        log.Error("cook: {}", State->LastError);
        return false;
    }
    if (Project_ == nullptr || Assets_ == nullptr)
    {
        State->LastError = "no project or asset system is open";
        log.Error("cook: {}", State->LastError);
        return false;
    }

    const ResolvedCookGraph graph = ResolveDocumentCookGraph(profile);
    if (!graph.Valid)
    {
        State->LastError = graph.Error;
        log.Error("cook: invalid profile '{}': {}", profile.Name, graph.Error);
        return false;
    }

    const double cellSize = ReadDouble(Engine_, "editor.cook.cell_size", 16.0);
    const LightingCookParams lighting = ReadLightingParams(Engine_);
    const std::filesystem::path assetsRoot =
        std::filesystem::path(Project_->Directory) / "assets";
    const DocumentCookOptions options{
        .Profile = &profile,
        .ForceRebuild = forceRebuild,
        .Control = std::make_shared<CookControl>(),
    };

    if (World_.IsWorld())
    {
        if (World_.IsDirty())
        {
            if (!World_.HasSaveTarget() || !World_.SaveWorld())
            {
                State->LastError = "save the world before cooking";
                log.Error("cook: {}", State->LastError);
                return false;
            }
        }

        std::string inputError;
        std::optional<WorldCookInput> input = CollectWorldCookInput(
            World_, assetsRoot, cellSize, Engine_.Logging(), Assets_, lighting,
            options, &inputError);
        if (!input.has_value())
        {
            State->LastError = inputError;
            log.Error("cook: {}", inputError);
            return false;
        }

        State->Active = true;
        State->Cancelling = false;
        State->ProfileName = profile.Name;
        State->OrderedSteps = graph.OrderedSteps;
        State->LastError.clear();
        State->Control = options.Control;
        const std::string worldName = std::filesystem::path(
            std::string(World_.WorldPath())).stem().string();
        const std::string zoneName = ZoneIdToString(World_.FocusZone());
        auto inputBox = std::make_shared<std::optional<WorldCookInput>>(
            std::move(*input));
        // A cook can outlive the session that started it, and the project whose
        // assets it would mount; its result then goes nowhere.
        const std::weak_ptr<SharedState> session = State;
        Task = Engine_.Tasks().Submit<WorldCookResult>(
            [inputBox, assetsRoot]() mutable
            {
                LoggingProvider workerLogging;
                WorldCookInput value = std::move(inputBox->value());
                inputBox->reset();
                return ExecuteWorldCook(
                    std::move(value), assetsRoot, workerLogging);
            },
            [session, worldName, zoneName, assetsRoot, assets = Assets_](WorldCookResult result)
            {
                const std::shared_ptr<SharedState> state = session.lock();
                if (state == nullptr)
                    return;
                state->Active = false;
                state->Cancelling = false;
                if (!result.Success)
                {
                    state->LastError = result.Error;
                    return;
                }
                MountWorldCook(assetsRoot, *assets, result.CookedManifestPath);
                state->LastError.clear();
                state->LastWorld = worldName;
                state->LastZone = zoneName;
                ++state->PublicationSerial;
            });
        return true;
    }

    // Same rule as world mode above: the cook must be a function of what is on
    // disk, so unsaved authoring edits reach the file before they reach a
    // cooked artifact.
    if (EditorDocument& focus = World_.FocusDocument(); focus.IsDirty())
    {
        if (!focus.HasFilePath() || !focus.Save())
        {
            State->LastError = "save the level before cooking";
            log.Error("cook: {}", State->LastError);
            return false;
        }
    }

    if (levelName.empty())
        levelName = StandaloneCookName(World_.FocusDocument());

    std::string inputError;
    std::optional<DocumentCookInput> input = CollectLevelCookInput(
        World_.FocusDocument(), assetsRoot, cellSize, Engine_.Logging(), Assets_,
        lighting, options, &inputError);
    if (!input.has_value())
    {
        State->LastError = inputError;
        log.Error("cook: {}", inputError);
        return false;
    }

    State->Active = true;
    State->Cancelling = false;
    State->ProfileName = profile.Name;
    State->OrderedSteps = graph.OrderedSteps;
    State->LastError.clear();
    State->Control = options.Control;

    const std::string sourceRel = StandaloneCookSource(World_.FocusDocument(), levelName);
    auto inputBox = std::make_shared<std::optional<DocumentCookInput>>(
        std::move(*input));
    const std::weak_ptr<SharedState> session = State; // as above
    Task = Engine_.Tasks().Submit<DocumentCookResult>(
        [inputBox, levelName, sourceRel, assetsRoot]() mutable
        {
            LoggingProvider workerLogging;
            DocumentCookInput value = std::move(inputBox->value());
            inputBox->reset();
            return ExecuteDocumentCook(std::move(value), levelName, sourceRel,
                                       assetsRoot, workerLogging);
        },
        [session, levelName, sourceRel, assetsRoot, assets = Assets_](DocumentCookResult result)
        {
            const std::shared_ptr<SharedState> state = session.lock();
            if (state == nullptr)
                return;
            state->Active = false;
            state->Cancelling = false;
            if (!result.Success)
            {
                state->LastError = result.Error;
                return;
            }
            // What the cook wrote resolves in this editor from now on: the
            // compiled view reads the new cells, not the startup scan's.
            MountCookedScene(ResolveContentRoot(assetsRoot), *assets, result.CookedScenePath);
            state->LastError.clear();
            state->LastWorld.clear();
            state->LastZone.clear();
            state->Last = Record{
                .CookedScenePath = result.CookedScenePath,
                .ContentRoot = assetsRoot,
                .ContentHash = result.ContentHash,
                .Serial = state->Last.Serial + 1,
                .ProbeVolumeCount = static_cast<std::uint32_t>(result.ProbeVolumeCount),
                .ProbeCount = static_cast<std::uint32_t>(result.ProbeCount),
                .Map = sourceRel.ends_with(".sscene")
                    ? sourceRel.substr(0, sourceRel.size() - sizeof(".sscene") + 1)
                    : "levels/" + levelName,
                .ProfileId = result.ProfileId,
                .ReusedSteps = std::move(result.ReusedSteps),
                .CacheHit = result.CacheHit,
            };
            ++state->PublicationSerial;
        });
    return true;
}

bool CookSession::StartById(std::string_view profileId,
                            bool forceRebuild,
                            std::string levelName)
{
    std::vector<CookProfile> profiles = AvailableProfiles();
    const auto found = std::find_if(
        profiles.begin(), profiles.end(),
        [profileId](const CookProfile& profile)
        {
            return profile.Id == profileId || profile.Name == profileId;
        });
    if (found == profiles.end())
    {
        State->LastError = "unknown cook profile '" + std::string(profileId) + "'";
        Engine_.Logging().GetLogger<CookSession>().Error("cook: {}", State->LastError);
        return false;
    }
    return Start(*found, forceRebuild, std::move(levelName));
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
        Engine_.Logging().GetLogger<CookSession>().Warn(
            "cook: a cook is running; dependents of the saved scenes are not recooked");
        return;
    }
    (void)RecookComposedDependents(savedSources, std::filesystem::path(Project_->Directory) / "assets",
                                   ReadDouble(Engine_, "editor.cook.cell_size", 16.0), Engine_.Logging(), Assets_);
}

void CookSession::Cancel()
{
    if (!State->Active)
        return;
    State->Cancelling = true;
    if (State->Control != nullptr)
        State->Control->RequestCancel();
    if (Task.IsValid() && Engine_.Tasks().Cancel(Task))
    {
        State->Active = false;
        State->Cancelling = false;
        State->LastError = "cook cancelled";
    }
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
    status.ProfileName = State->ProfileName;
    status.LastError = State->LastError;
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

const std::string& CookSession::LastCookedWorld() const
{
    return State->LastWorld;
}

const std::string& CookSession::LastCookedZone() const
{
    return State->LastZone;
}

const std::optional<CookSession::Publication>& CookSession::FocusPublication()
{
    const EditorDocument& focus = World_.FocusDocument();
    std::string key = std::to_string(State->PublicationSerial) + '|';
    if (World_.IsWorld())
        key += std::string(World_.WorldPath()) + '|'
            + (World_.IsWorldSceneFocused() ? std::string("world scene") : ZoneIdToString(World_.FocusZone()));
    else if (Project_ != nullptr)
        key += StandaloneCookScenePath(std::filesystem::path(Project_->Directory) / "assets", focus).generic_string();
    if (key == FocusPublishedKey)
        return FocusPublished;
    FocusPublishedKey = std::move(key);
    FocusPublished.reset();
    if (Project_ == nullptr)
        return FocusPublished;

    const std::filesystem::path assetsRoot = std::filesystem::path(Project_->Directory) / "assets";
    Publication found;
    found.ContentRoot = assetsRoot;
    if (World_.IsWorld())
    {
        const std::string worldStem = std::filesystem::path(std::string(World_.WorldPath())).stem().string();
        found.Scene = WorldCookScenePath(assetsRoot, worldStem,
                                         World_.IsWorldSceneFocused() ? std::nullopt
                                                                      : std::optional<ZoneId>(World_.FocusZone()));
        found.ThisSession = State->LastWorld == worldStem;
    }
    else
    {
        found.Scene = StandaloneCookScenePath(assetsRoot, focus);
        found.ThisSession = State->Last.Serial != 0 && State->Last.CookedScenePath == found.Scene;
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
