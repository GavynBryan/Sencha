#include <gtest/gtest.h>
#include <core/config/EngineConfig.h>

#include <filesystem>
#include <fstream>
#include <string>

namespace
{
    std::filesystem::path WriteTempConfig(const std::string& text)
    {
        std::filesystem::path path =
            std::filesystem::temp_directory_path() / "sencha_engine_config_test.json";
        std::ofstream file(path, std::ios::binary);
        file << text;
        return path;
    }
}

TEST(EngineConfig, DefaultsDescribeLaunchableEngine)
{
    EngineConfig config;

    EXPECT_EQ(config.App.Name, "Sencha Application");
    EXPECT_TRUE(config.Window.Title.empty()) << "the window takes the application's name";
    EXPECT_TRUE(config.Runtime.ContentRoots.empty());
    EXPECT_EQ(config.Window.Width, 1280u);
    EXPECT_EQ(config.Window.Height, 720u);
    EXPECT_EQ(config.Window.GraphicsApi, WindowGraphicsApi::Vulkan);
    EXPECT_DOUBLE_EQ(config.Runtime.FixedTickRate, 60.0);
    EXPECT_DOUBLE_EQ(config.Runtime.TargetFps, 0.0);
    EXPECT_EQ(config.Graphics.FramesInFlight, 2u);
    // Negative scores adapters normally; only an explicit index overrides it.
    EXPECT_EQ(config.Graphics.DeviceIndex, -1);
    EXPECT_TRUE(config.Debug.ConsoleLogging);
    EXPECT_TRUE(config.Console.UiEnabled);
    EXPECT_FALSE(config.Console.OpenOnStart);
    EXPECT_TRUE(config.Console.PauseOnOpen);
    EXPECT_EQ(config.Console.HistoryCapacity, 256);
    // A default configuration is an application, and persists nothing: the
    // host that wants an archive names a directory for it.
    EXPECT_TRUE(config.Runtime.ApplicationShell);
    EXPECT_TRUE(config.Console.SettingsRoot.empty());
}

TEST(EngineConfig, LoadsAppWindowRuntimeGraphicsDebugAndAudio)
{
    const std::filesystem::path path = WriteTempConfig(R"({
        "app": {
            "name": "Cube Demo"
        },
        "window": {
            "title": "Sencha Cube Demo",
            "width": 1600,
            "height": 900,
            "mode": "borderless_fullscreen",
            "graphics_api": "vulkan",
            "resizable": false,
            "visible": true
        },
        "runtime": {
            "fixed_tick_rate": 120,
            "target_fps": 240,
            "resize_settle_seconds": 0.25,
            "application_shell": false
        },
        "graphics": {
            "frames_in_flight": 3,
            "enable_validation": false,
            "device_index": 1
        },
        "debug": {
            "console_logging": false,
            "log_level": "warning",
            "log_root": "/var/log/sencha"
        },
        "console": {
            "ui_enabled": true,
            "open_on_start": true,
            "pause_on_open": false,
            "history_capacity": 64,
            "settings_root": "/var/lib/sencha",
            "cvars": {
                "r": { "target_fps": 144 },
                "game": { "player": { "name": "Ada" } }
            },
            "exec": [ "autoexec.cfg" ]
        },
        "audio": {
            "buses": [
                { "name": "Sfx", "maxVoices": 8, "volume": 0.75, "rings": true },
                { "name": "Steps", "parent": "Sfx", "lowPassHz": 900, "sliderLabel": "Footsteps" }
            ]
        }
    })");

    EngineConfigError error;
    std::optional<EngineConfig> loaded = LoadEngineConfig(path.string().c_str(), &error);

    ASSERT_TRUE(loaded) << error.Message;
    EXPECT_EQ(loaded->App.Name, "Cube Demo");
    EXPECT_EQ(loaded->Window.Title, "Sencha Cube Demo");
    EXPECT_EQ(loaded->Window.Width, 1600u);
    EXPECT_EQ(loaded->Window.Height, 900u);
    EXPECT_EQ(loaded->Window.Mode, WindowMode::BorderlessFullscreen);
    EXPECT_EQ(loaded->Window.GraphicsApi, WindowGraphicsApi::Vulkan);
    EXPECT_FALSE(loaded->Window.Resizable);
    EXPECT_TRUE(loaded->Window.Visible);
    EXPECT_DOUBLE_EQ(loaded->Runtime.FixedTickRate, 120.0);
    EXPECT_DOUBLE_EQ(loaded->Runtime.TargetFps, 240.0);
    EXPECT_DOUBLE_EQ(loaded->Runtime.ResizeSettleSeconds, 0.25);
    EXPECT_EQ(loaded->Graphics.FramesInFlight, 3u);
    EXPECT_FALSE(loaded->Graphics.EnableValidation);
    EXPECT_EQ(loaded->Graphics.DeviceIndex, 1);
    EXPECT_FALSE(loaded->Debug.ConsoleLogging);
    EXPECT_EQ(loaded->Debug.MinLogLevel, LogLevel::Warning);
    EXPECT_EQ(loaded->Debug.LogRoot, "/var/log/sencha");
    EXPECT_TRUE(loaded->Console.UiEnabled);
    EXPECT_TRUE(loaded->Console.OpenOnStart);
    EXPECT_FALSE(loaded->Console.PauseOnOpen);
    EXPECT_EQ(loaded->Console.HistoryCapacity, 64);
    EXPECT_FALSE(loaded->Runtime.ApplicationShell);
    EXPECT_EQ(loaded->Console.SettingsRoot, "/var/lib/sencha");
    ASSERT_EQ(loaded->Console.CVars.size(), 2u);
    EXPECT_EQ(loaded->Console.CVars[0].Name, "r.target_fps");
    EXPECT_EQ(loaded->Console.CVars[0].Value, "144");
    EXPECT_EQ(loaded->Console.CVars[1].Name, "game.player.name");
    EXPECT_EQ(loaded->Console.CVars[1].Value, "Ada");
    ASSERT_EQ(loaded->Console.ExecScripts.size(), 1u);
    EXPECT_EQ(loaded->Console.ExecScripts[0], "autoexec.cfg");
    ASSERT_EQ(loaded->Audio.Buses.size(), 2u);
    EXPECT_EQ(loaded->Audio.Buses[0].Name, "Sfx");
    EXPECT_FLOAT_EQ(loaded->Audio.Buses[0].Volume, 0.75f);
    EXPECT_EQ(loaded->Audio.Buses[1].Parent, "Sfx");
    EXPECT_TRUE(loaded->Audio.Buses[0].Rings);
    EXPECT_FALSE(loaded->Audio.Buses[1].Rings);
    EXPECT_FLOAT_EQ(loaded->Audio.Buses[1].LowPassHz, 900.0f);
    EXPECT_EQ(loaded->Audio.Buses[1].SliderLabel, "Footsteps");

    std::filesystem::remove(path);
}

TEST(EngineConfig, RejectsInvalidFixedTickRate)
{
    const std::filesystem::path path = WriteTempConfig(R"({
        "runtime": {
            "fixed_tick_rate": 0
        }
    })");

    EngineConfigError error;
    std::optional<EngineConfig> loaded = LoadEngineConfig(path.string().c_str(), &error);

    EXPECT_FALSE(loaded);
    EXPECT_NE(error.Message.find("fixedTickRate"), std::string::npos);

    std::filesystem::remove(path);
}

TEST(EngineConfig, RejectsInvalidWindowGraphicsApi)
{
    const std::filesystem::path path = WriteTempConfig(R"({
        "window": {
            "graphics_api": "directx"
        }
    })");

    EngineConfigError error;
    std::optional<EngineConfig> loaded = LoadEngineConfig(path.string().c_str(), &error);

    EXPECT_FALSE(loaded);
    EXPECT_NE(error.Message.find("graphicsApi"), std::string::npos);

    std::filesystem::remove(path);
}

TEST(EngineConfig, AnAudioBusFieldThatMakesNoSenseIsNamedInTheError)
{
    const std::pair<const char*, const char*> cases[] = {
        { "lowPassHz", "0" }, { "lowPassHz", "\"low\"" }, { "volume", "\"loud\"" },
        { "muted", "1" },     { "rings", "1" },           { "parent", "2" },          { "sliderLabel", "true" },
    };
    for (const auto& [key, value] : cases)
    {
        const std::string json =
            std::string(R"({ "audio": { "buses": [ { "name": "Sfx", ")") + key + "\": " + value + " } ] } }";
        const std::filesystem::path path = WriteTempConfig(json);
        EngineConfigError error;
        EXPECT_FALSE(LoadEngineConfig(path.string().c_str(), &error).has_value()) << json;
        EXPECT_NE(error.Message.find(key), std::string::npos) << error.Message;
        std::filesystem::remove(path);
    }
}

TEST(EngineConfig, ClientDecorationsIsARequestOffByDefault)
{
    EXPECT_FALSE(EngineConfig{}.Window.ClientDecorations);

    const std::filesystem::path snake = WriteTempConfig(R"({ "window": { "client_decorations": true } })");
    std::optional<EngineConfig> loaded = LoadEngineConfig(snake.string().c_str(), nullptr);
    ASSERT_TRUE(loaded.has_value());
    EXPECT_TRUE(loaded->Window.ClientDecorations);
    std::filesystem::remove(snake);

    const std::filesystem::path camel = WriteTempConfig(R"({ "window": { "clientDecorations": false } })");
    loaded = LoadEngineConfig(camel.string().c_str(), nullptr);
    ASSERT_TRUE(loaded.has_value());
    EXPECT_FALSE(loaded->Window.ClientDecorations);
    std::filesystem::remove(camel);

    const std::filesystem::path bad = WriteTempConfig(R"({ "window": { "client_decorations": "yes" } })");
    EngineConfigError error;
    EXPECT_FALSE(LoadEngineConfig(bad.string().c_str(), &error).has_value());
    EXPECT_FALSE(error.Message.empty());
    std::filesystem::remove(bad);
}
