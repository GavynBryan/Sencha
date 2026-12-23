// The light probes of a world and its zones on a real device: only there does a volume take a slot,
// and only frames that were drawn give one back.

#include <app/DefaultRenderPipeline.h>
#include <app/Engine.h>
#include <app/EngineSchedule.h>
#include <app/Game.h>
#include <app/GameContexts.h>
#include <app/LevelChange.h>
#include <app/LoadedLevel.h>
#include <app/RuntimeContent.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetRegistry.h>
#include <core/logging/LoggingProvider.h>
#include <render/ProbeVolumeSet.h>
#include <world/RuntimeWorld.h>
#include <world/scene/SmapFormat.h>
#include <zone/CookedWorldFile.h>
#include <zone/WorldPartitionManifest.h>

#include <DeviceTestSupport.h>
#include <ScopedEnv.h>
#include <SidecarFiles.h>

#include <SDL3/SDL.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace
{
constexpr ZoneId kNear{ 0xa1 };
constexpr ZoneId kFar{ 0xa2 };
constexpr GraphId kGraph{ 0xb1 };
constexpr std::size_t kInWorldScene = kMaxActiveProbeVolumes - 1;

class ProbeGame final : public Game
{
public:
    using Condition = std::function<bool(ProbeGame&)>;
    using Action = std::function<void(ProbeGame&)>;
    struct Stage
    {
        std::string Name;
        Action Begin;
        Condition Reached;
    };

    explicit ProbeGame(std::vector<Stage> stages) : Stages(std::move(stages)) {}

    void OnConfigure(GameConfigureContext& ctx) override
    {
        ctx.Config.App.Name = "World Probe Test";
        ctx.Config.Window.GraphicsApi = WindowGraphicsApi::Vulkan;
        ctx.Config.Window.Width = 320;
        ctx.Config.Window.Height = 240;
        ctx.Config.Graphics.EnableValidation = true;
        ctx.Config.Debug.ConsoleLogging = false;
        ctx.Config.Runtime.ContentRoots = {};
        // Only the focus zone is wanted, and one that is not goes at once.
        ctx.Config.Runtime.StreamingHopCount = 0;
        ctx.Config.Runtime.StreamingLingerSeconds = 0.0;
    }

    void OnRegisterSystems(SystemRegisterContext& ctx) override { ctx.Schedule.Register<FrameHook>().Host = this; }

    void OnStart(GameStartupContext&) override
    {
        GetEngine().Logging().AddSink<ValidationErrorCount>(ValidationErrors);
        WorldPartitionManifest world;
        world.Name = "Halls";
        world.Graphs.push_back({ .Id = kGraph, .Name = "Halls" });
        world.CookedWorldSceneRef = AddScene("world", kInWorldScene);
        for (const ZoneId id : { kNear, kFar })
        {
            const std::string name = id == kNear ? "near" : "far";
            const double x = id == kNear ? 0.0 : 100.0;
            ZoneHeader zone;
            zone.Id = id;
            zone.Graph = kGraph;
            zone.SceneRef = "levels/" + name + ".sscene";
            zone.Bounds = Aabb3d::FromMinMax(Vec3d(x, 0, 0), Vec3d(x + 10, 4, 10));
            zone.CookedSceneRef = AddScene(name, 1);
            world.Zones.push_back(zone);
        }
        world.StartZone = kNear;
        Add(RefByPath(AssetType::World, "asset://worlds/halls.swmap"), EncodeCookedWorld(world));
    }

    // Between two frames, so nothing the first level drew with has retired when the second comes.
    void OnShutdown(GameShutdownContext&) override
    {
        Level().Unload();
        EXPECT_EQ(Probes().ResidentVolumeCount(), 0u);
        Load();
        EXPECT_EQ(Probes().WaitingVolumeCount(), kInWorldScene);
        Level().Unload();
        EXPECT_EQ(Probes().WaitingVolumeCount(), 0u) << "a volume does not outlive its level";
    }

    using Game::GetEngine;
    LoadedLevel& Level() { return GetEngine().Level(); }
    ProbeVolumeSet& Probes() { return GetEngine().GetRenderPipeline()->GetProbeVolumes(); }

    void Load()
    {
        const ConsoleResult loaded = Level().LoadWorld("halls", kNear);
        EXPECT_TRUE(loaded.Succeeded()) << (loaded.Output.empty() ? std::string() : loaded.Output[0].Text);
    }

    [[nodiscard]] bool IsOnlyAt(ZoneId zone)
    {
        return Level().PlayZone() == zone && Level().Residency() == LevelResidency::Resident
            && GetEngine().World().FindZone(zone == kNear ? kFar : kNear) == nullptr;
    }

    [[nodiscard]] bool EveryVolumeHasASlot()
    {
        return Probes().ResidentVolumeCount() == kMaxActiveProbeVolumes && Probes().WaitingVolumeCount() == 0;
    }

    std::atomic<int> ValidationErrors{ 0 };
    std::size_t Finished = 0;
    std::size_t MostWaiting = 0;

private:
    struct FrameHook
    {
        ProbeGame* Host = nullptr;
        void FrameUpdate(FrameUpdateContext&) { Host->RunFrame(); }
    };

    void RunFrame()
    {
        constexpr int kFrameLimit = 3000;
        if (Finished == Stages.size())
            return;
        const Stage& stage = Stages[Finished];
        if (!std::exchange(Began, true))
            stage.Begin(*this);
        MostWaiting = std::max(MostWaiting, Probes().WaitingVolumeCount());
        const bool stuck = ++Frames > kFrameLimit;
        EXPECT_FALSE(stuck) << stage.Name << ": " << Probes().ResidentVolumeCount() << " resident, "
                            << Probes().WaitingVolumeCount() << " waiting, " << Probes().RetiringVolumeCount()
                            << " retiring";
        if (!stuck && !stage.Reached(*this))
            return;
        Began = false;
        if (stuck || ++Finished == Stages.size())
            GetEngine().RequestExit();
    }

    void Add(const AssetRef& ref, std::vector<std::byte> bytes)
    {
        EXPECT_TRUE(GetEngine().Content().Assets().Registry.Register(InMemory(ref, std::move(bytes)))) << ref.Path;
    }

    AssetRef AddScene(const std::string& name, std::size_t volumes)
    {
        const AssetRef probes = RefByPath(AssetType::ProbeVolume, "asset://levels/" + name + ".sprobe");
        Add(probes, ProbeFileOf(0, volumes));
        SmapContents contents;
        contents.Sidecars.Probes = probes;
        std::vector<std::byte> bytes;
        SmapError error;
        EXPECT_TRUE(WriteSmap(contents, GetEngine().SceneSerializers(), bytes, &error))
            << error.Message;
        AssetRef scene = RefByPath(AssetType::Scene, "asset://levels/" + name + ".smap");
        Add(scene, std::move(bytes));
        return scene;
    }

    std::vector<Stage> Stages;
    bool Began = false;
    int Frames = 0;
};
} // namespace

// The world scene and one zone fill every slot, so each zone and each load that follows needs one still held.
TEST(WorldProbeResidency, AVolumeThatFindsEverySlotTakenGetsTheNextOneFreed)
{
    if (!DisplayAvailable())
        GTEST_SKIP() << "no display; frames retire only where they are drawn";
    const ScopedEnv presentMode("SENCHA_PRESENT_MODE", "IMMEDIATE");
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");

    const auto settledAt = [](ZoneId zone) {
        return [zone](ProbeGame& game) { return game.IsOnlyAt(zone) && game.EveryVolumeHasASlot(); };
    };
    const std::vector<ProbeGame::Stage> stages{
        { "load",
          [](ProbeGame& game) {
              game.Load();
              EXPECT_EQ(game.Probes().ResidentVolumeCount(), kInWorldScene) << "the world scene's come with it";
          },
          settledAt(kNear) },
        { "stream", [](ProbeGame& game) { EXPECT_TRUE(game.Level().FocusZone(kFar).Succeeded()); }, settledAt(kFar) },
        { "reload",
          [](ProbeGame& game) {
              EXPECT_EQ(game.GetEngine().LevelChanges().Request(
                            LevelChangeRequest::Travel({ .Kind = LevelKind::World, .Name = "halls" }, LevelMemory::Authored)
                                .Focused(kNear)),
                        LevelChangeAdmission::Accepted);
          },
          [&](ProbeGame& game) {
              return game.GetEngine().LevelChanges().Status() != LevelChangeStatus::Pending && settledAt(kNear)(game);
          } },
    };

    ProbeGame game(stages);
    EngineConfig config;
    GameConfigureContext configure{ .Config = config };
    game.OnConfigure(configure);
    Engine engine(config);
    ASSERT_EQ(engine.Run(game), 0);
    engine.Shutdown();
    EXPECT_EQ(game.Finished, stages.size());
    EXPECT_GE(game.MostWaiting, kInWorldScene) << "the reload never found the slots still held";
    EXPECT_EQ(game.ValidationErrors.load(), 0);
}
