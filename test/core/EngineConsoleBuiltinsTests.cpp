#include <gtest/gtest.h>

#include <app/EngineConsoleBuiltins.h>
#include <core/console/ConsoleRegistry.h>
#include <core/console/ConsoleService.h>
#include <core/json/JsonParser.h>
#include <core/logging/LogHistory.h>
#include <core/logging/LoggingProvider.h>
#include <debug/DebugService.h>
#include <profiling/RenderCapture.h>
#include <runtime/FrameDriver.h>
#include <runtime/RuntimeFrameLoop.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>

namespace
{
    struct DebugFixture
    {
        LoggingProvider Logging;
        LogHistory History;
        DebugService Debug{ Logging, History };
        EngineConsoleConfig Config;
    };
}

TEST(EngineConsoleBuiltins, RegistersExpectedEngineCVars)
{
    ConsoleService console;
    DebugFixture debug;
    EngineRuntimeConfig runtime;
    RuntimeFrameLoop loop;
    std::unique_ptr<FrameDriver> driver;

    ConsoleRegistry& registry = console.Registry();
    EngineConsoleBuiltins::RegisterConsoleCVars(registry, debug.Debug, debug.Config);
    EngineConsoleBuiltins::RegisterRuntimeCVars(registry, loop, runtime);
    EngineConsoleBuiltins::RegisterFramePacingCVars(registry, runtime, driver);

    EXPECT_NE(registry.FindCVar("console.ui_enabled"), nullptr);
    EXPECT_NE(registry.FindCVar("console.open"), nullptr);
    EXPECT_NE(registry.FindCVar("console.history_capacity"), nullptr);
    EXPECT_NE(registry.FindCVar("r.target_fps"), nullptr);
    EXPECT_NE(registry.FindCVar("time.timescale"), nullptr);
    EXPECT_NE(registry.FindCVar("time.fixed_tick_rate"), nullptr);
    EXPECT_NE(registry.FindCVar("render.shadow.darkness"), nullptr);
    EXPECT_NE(registry.FindCVar("render.shadow.softness"), nullptr);
    EXPECT_NE(registry.FindCVar("render.shadow.bias_const"), nullptr);
    EXPECT_NE(registry.FindCVar("render.shadow.bias_slope"), nullptr);
    EXPECT_NE(registry.FindCVar("render.shadow.max_spot"), nullptr);
    EXPECT_NE(registry.FindCVar("render.shadow.max_point"), nullptr);
    EXPECT_NE(registry.FindCVar("render.shadow.max_views_per_frame"), nullptr);
    EXPECT_NE(registry.FindCVar("render.shadow.min_invalidated_views_per_frame"), nullptr);
}

TEST(EngineConsoleBuiltins, TheLogLevelCVarSetsWhatIsLoggedAndRefusesAnUnknownName)
{
    ConsoleService console;
    LoggingProvider logging;
    logging.SetMinLevel(LogLevel::Info);
    ConsoleRegistry& registry = console.Registry();
    EngineConsoleBuiltins::RegisterLoggingCVars(registry, logging);
    const auto set = [&](const char* level) {
        return registry.SetCVarFromString("log.level", level, { "console" }, ConsolePhase::EngineReady).Succeeded();
    };

    EXPECT_EQ(std::get<std::string>(registry.FindCVar("log.level")->CurrentValue), "info");
    EXPECT_TRUE(set("error"));
    EXPECT_EQ(logging.GetMinLevel(), LogLevel::Error);
    EXPECT_FALSE(set("loud"));
    EXPECT_EQ(logging.GetMinLevel(), LogLevel::Error);
}

TEST(EngineConsoleBuiltins, ShadowBudgetsReadCVarsAndDefaultWithoutARegistry)
{
    const ShadowResidencyBudgets defaults =
        EngineConsoleBuiltins::ReadShadowResidencyBudgets(nullptr);
    EXPECT_EQ(defaults.MaxSlots, 8u);
    EXPECT_EQ(defaults.MaxPointSlots, 4u);
    EXPECT_EQ(defaults.MaxViewsPerFrame, 12u);
    EXPECT_EQ(defaults.MinInvalidatedViewsPerFrame, 1u);

    ConsoleRegistry registry;
    RuntimeFrameLoop loop;
    EngineRuntimeConfig runtime;
    EngineConsoleBuiltins::RegisterRuntimeCVars(registry, loop, runtime);

    EXPECT_TRUE(registry.SetCVar("render.shadow.max_spot", 3.0, { "test" },
                                 ConsolePhase::EngineReady).Succeeded());
    EXPECT_TRUE(registry.SetCVar("render.shadow.max_point", 2.0, { "test" },
                                 ConsolePhase::EngineReady).Succeeded());
    EXPECT_TRUE(registry.SetCVar("render.shadow.max_views_per_frame", 0.0, { "test" },
                                 ConsolePhase::EngineReady).Succeeded());
    EXPECT_TRUE(registry.SetCVar("render.shadow.min_invalidated_views_per_frame", 2.0,
                                 { "test" }, ConsolePhase::EngineReady).Succeeded());

    const ShadowResidencyBudgets budgets =
        EngineConsoleBuiltins::ReadShadowResidencyBudgets(&registry);
    EXPECT_EQ(budgets.MaxSlots, 3u);
    EXPECT_EQ(budgets.MaxPointSlots, 2u);
    EXPECT_EQ(budgets.MaxViewsPerFrame, 0u);
    EXPECT_EQ(budgets.MinInvalidatedViewsPerFrame, 2u);
}

TEST(EngineConsoleBuiltins, ProfileModeCVarWritesThePendingModeAndIgnoresUnknowns)
{
    ConsoleRegistry registry;
    RenderProfileMode pending = RenderProfileMode::Off;
    EngineConsoleBuiltins::RegisterProfilingCVars(registry, pending);

    EXPECT_TRUE(registry.SetCVar("render.profile.mode", std::string{ "gpu" },
                                 { "test" }, ConsolePhase::EngineReady).Succeeded());
    EXPECT_EQ(pending, RenderProfileMode::Gpu);

    EXPECT_TRUE(registry.SetCVar("render.profile.mode", std::string{ "bogus" },
                                 { "test" }, ConsolePhase::EngineReady).Succeeded());
    EXPECT_EQ(pending, RenderProfileMode::Gpu);

    EXPECT_TRUE(registry.SetCVar("render.profile.mode", std::string{ "off" },
                                 { "test" }, ConsolePhase::EngineReady).Succeeded());
    EXPECT_EQ(pending, RenderProfileMode::Off);
#ifndef SENCHA_ENABLE_RENDER_PROFILING
    EXPECT_EQ(registry.FindCVar("render.debug.view"), nullptr);
#endif
}

#ifdef SENCHA_ENABLE_RENDER_PROFILING
TEST(EngineConsoleBuiltins, DebugViewCVarAcceptsOnlyCompiledDiagnosticModes)
{
    ConsoleRegistry registry;
    RenderProfileMode pending = RenderProfileMode::Off;
    EngineConsoleBuiltins::RegisterProfilingCVars(registry, pending);

    const CVarMetadata* debug = registry.FindCVar("render.debug.view");
    ASSERT_NE(debug, nullptr);
    EXPECT_TRUE(registry.SetCVar(
        "render.debug.view", std::string{ "shadow_raw" }, { "test" },
        ConsolePhase::EngineReady).Succeeded());
    EXPECT_EQ(std::get<std::string>(debug->CurrentValue), "shadow_raw");

    // Every compiled diagnostic channel must be selectable, including the
    // baked-lighting trio at the end of the enum.
    EXPECT_TRUE(registry.SetCVar(
        "render.debug.view", std::string{ "baked_ao" }, { "test" },
        ConsolePhase::EngineReady).Succeeded());
    EXPECT_EQ(std::get<std::string>(debug->CurrentValue), "baked_ao");

    const ConsoleResult invalid = registry.SetCVar(
        "render.debug.view", std::string{ "probe_selection" }, { "test" },
        ConsolePhase::EngineReady);
    EXPECT_EQ(invalid.Status, ConsoleStatus::ValidationFailed);
    EXPECT_EQ(std::get<std::string>(debug->CurrentValue), "baked_ao");
}

TEST(EngineConsoleBuiltins, CaptureCommandsGateOnModeAndWriteParseableJson)
{
    ConsoleService console;
    console.AdvancePhase(ConsolePhase::EngineReady);
    RenderCapture capture;
    RenderProfileMode pendingMode = RenderProfileMode::Off;
    std::string captureOutput;
    EngineConsoleBuiltins::RegisterCaptureCommands(
        console.Registry(), capture, pendingMode, captureOutput);

    // render.capture.output stores the shutdown-flush path.
    EXPECT_TRUE(captureOutput.empty());
    EXPECT_TRUE(console.Registry().SetCVar(
        "render.capture.output", std::string{ "run.json" }, { "test" },
        ConsolePhase::EngineReady).Succeeded());
    EXPECT_EQ(captureOutput, "run.json");

    ConsoleResult denied = console.ExecuteTokens(
        { "render.capture.start" }, { "test" });
    EXPECT_NE(denied.Status, ConsoleStatus::Ok);
    EXPECT_FALSE(capture.IsRecording());

    pendingMode = RenderProfileMode::Capture;
    EXPECT_TRUE(console.ExecuteTokens(
        { "render.capture.start", "8" }, { "test" }).Succeeded());
    EXPECT_TRUE(capture.IsRecording());

    TimingFrameSample timing;
    timing.RawDtSeconds = 0.008;
    RenderStats stats;
    stats.FrameIndex = 42;
    capture.Append(timing, stats);

    EXPECT_TRUE(console.ExecuteTokens(
        { "render.capture.stop" }, { "test" }).Succeeded());
    EXPECT_FALSE(capture.IsRecording());
    EXPECT_EQ(capture.Size(), 1u);

    const std::string path = (std::filesystem::temp_directory_path()
        / "sencha_capture_test.json").string();
    EXPECT_TRUE(console.ExecuteTokens(
        { "render.capture.write", path }, { "test" }).Succeeded());

    std::ifstream file(path);
    ASSERT_TRUE(file.is_open());
    std::stringstream buffer;
    buffer << file.rdbuf();
    JsonParseError error;
    const std::optional<JsonValue> parsed = JsonParse(buffer.str(), &error);
    ASSERT_TRUE(parsed.has_value()) << error.Message;
    EXPECT_EQ(parsed->Find("frame_count")->AsNumber(), 1.0);
    file.close();
    std::filesystem::remove(path);
}
#endif

TEST(EngineConsoleBuiltins, ConfigAssignmentsSetRegisteredAndQueueUnknownCVars)
{
    ConsoleService console;
    DebugFixture debug;
    ConsoleRegistry& registry = console.Registry();
    EngineConsoleBuiltins::RegisterConsoleCVars(registry, debug.Debug, debug.Config);

    EngineConsoleConfig config;
    config.CVars.push_back({ "console.history_capacity", "32" });
    config.CVars.push_back({ "game.future.value", "hello" });

    ConsoleResult result = EngineConsoleBuiltins::ApplyConfigAssignments(console, config);
    (void)result;

    const CVarMetadata* history = registry.FindCVar("console.history_capacity");
    ASSERT_NE(history, nullptr);
    EXPECT_EQ(std::get<std::int64_t>(history->CurrentValue), 32);
    ASSERT_EQ(registry.PendingAssignments().size(), 1u);
    EXPECT_EQ(registry.PendingAssignments()[0].Name, "game.future.value");
}

TEST(EngineConsoleBuiltins, ConsoleOpenReflectsDebugServiceWithoutDesync)
{
    ConsoleService console;
    DebugFixture debug;
    ConsoleRegistry& registry = console.Registry();
    EngineConsoleBuiltins::RegisterConsoleCVars(registry, debug.Debug, debug.Config);

    EXPECT_FALSE(debug.Debug.IsOpen());
    EXPECT_TRUE(registry.SetCVar("console.open", true, { "test" },
                                 ConsolePhase::EngineReady).Succeeded());
    EXPECT_TRUE(debug.Debug.IsOpen());
    ASSERT_NE(registry.FindCVar("console.open"), nullptr);
    EXPECT_TRUE(std::get<bool>(registry.FindCVar("console.open")->CurrentValue));

    debug.Debug.Close();
    EXPECT_FALSE(debug.Debug.IsOpen());
    EXPECT_FALSE(std::get<bool>(registry.FindCVar("console.open")->CurrentValue));
}

TEST(EngineConsoleBuiltins, PauseOnOpenStartsAtTheHostsChoiceAndIsArchivedOnceChanged)
{
    ConsoleService console;
    DebugFixture debug;
    debug.Config.PauseOnOpen = false;
    ConsoleRegistry& registry = console.Registry();
    EngineConsoleBuiltins::RegisterConsoleCVars(registry, debug.Debug, debug.Config);

    const CVarMetadata* pauseOnOpen = registry.FindCVar("console.pause_on_open");
    ASSERT_NE(pauseOnOpen, nullptr);
    EXPECT_FALSE(std::get<bool>(pauseOnOpen->DefaultValue));
    EXPECT_TRUE(HasFlag(pauseOnOpen->Flags, CVarFlags::Archive));

    EXPECT_TRUE(registry.SetCVar("console.pause_on_open", true, { "test" }, ConsolePhase::EngineReady).Succeeded());
    EXPECT_TRUE(debug.Config.PauseOnOpen);
}

TEST(EngineConsoleBuiltins, DebugUiScaleFollowsTheDisplayUnlessAWholeNumberInRangeIsAskedFor)
{
    ConsoleService console;
    DebugFixture debug;
    ConsoleRegistry& registry = console.Registry();
    EXPECT_EQ(EngineConsoleBuiltins::ReadDebugUiScale(registry), 0) << "a host without the cvar";
    EngineConsoleBuiltins::RegisterConsoleCVars(registry, debug.Debug, debug.Config);

    const auto set = [&](std::int64_t scale) {
        return registry.SetCVar("debug.ui.scale", scale, { "test" }, ConsolePhase::EngineReady).Succeeded();
    };
    EXPECT_EQ(EngineConsoleBuiltins::ReadDebugUiScale(registry), 0);
    EXPECT_TRUE(HasFlag(registry.FindCVar("debug.ui.scale")->Flags, CVarFlags::Archive));
    EXPECT_TRUE(set(2));
    EXPECT_EQ(EngineConsoleBuiltins::ReadDebugUiScale(registry), 2);
    EXPECT_FALSE(set(-1));
    EXPECT_FALSE(set(99));
    EXPECT_EQ(EngineConsoleBuiltins::ReadDebugUiScale(registry), 2);
}

TEST(EngineConsoleBuiltins, RuntimeCVarsUpdateRuntimeLoopAndRespectInitOnly)
{
    ConsoleRegistry registry;
    RuntimeFrameLoop loop;
    EngineRuntimeConfig runtime;

    EngineConsoleBuiltins::RegisterRuntimeCVars(registry, loop, runtime);

    EXPECT_TRUE(registry.SetCVar("time.timescale", 0.25, { "test" },
                                 ConsolePhase::EngineReady).Succeeded());
    EXPECT_FLOAT_EQ(loop.GetSimulationTimescale(), 0.25f);

    EXPECT_TRUE(registry.SetCVar("time.fixed_tick_rate", 120.0, { "test" },
                                 ConsolePhase::EngineReady).Succeeded());
    EXPECT_DOUBLE_EQ(runtime.FixedTickRate, 120.0);
    EXPECT_DOUBLE_EQ(loop.GetSimulationClock().GetFixedDt(), 1.0 / 120.0);

    ConsoleResult late = registry.SetCVar("time.fixed_tick_rate", 30.0, { "test" },
                                          ConsolePhase::SystemsRegistered);
    EXPECT_EQ(late.Status, ConsoleStatus::PhaseNotReady);
    EXPECT_DOUBLE_EQ(runtime.FixedTickRate, 120.0);
}

TEST(EngineConsoleBuiltins, FramePacingCVarUpdatesRuntimeConfigAndDriver)
{
    ConsoleRegistry registry;
    RuntimeFrameLoop loop;
    EngineRuntimeConfig runtime;
    std::unique_ptr<FrameDriver> driver = std::make_unique<FrameDriver>(loop);

    EngineConsoleBuiltins::RegisterFramePacingCVars(registry, runtime, driver);

    EXPECT_TRUE(registry.SetCVar("r.target_fps", 144.0, { "test" },
                                 ConsolePhase::EngineReady).Succeeded());
    EXPECT_DOUBLE_EQ(runtime.TargetFps, 144.0);
    EXPECT_DOUBLE_EQ(driver->GetTargetFps(), 144.0);
}

TEST(EngineConsoleBuiltins, OwnerUnregisterDoesNotRemoveEngineBuiltins)
{
    ConsoleService console;
    DebugFixture debug;
    ConsoleRegistry& registry = console.Registry();
    EngineConsoleBuiltins::RegisterConsoleCVars(registry, debug.Debug, debug.Config);
    ASSERT_TRUE(registry.RegisterCVar({
        .Name = "game.foo",
        .Owner = "game",
        .Type = CVarType::String,
        .DefaultValue = std::string{},
        .CurrentValue = std::string{},
    }));

    registry.UnregisterOwner("game");
    EXPECT_EQ(registry.FindCVar("game.foo"), nullptr);
    EXPECT_NE(registry.FindCVar("console.open"), nullptr);
}
