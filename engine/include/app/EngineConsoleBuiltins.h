#pragma once

#include <core/config/ConsoleConfig.h>
#include <core/config/RuntimeConfig.h>
#include <core/console/ConsoleTypes.h>
#include <profiling/RenderInstrumentation.h>
#include <render/ShadowResidency.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

class ConsoleRegistry;
class ConsoleService;
class DebugService;
class DefaultRenderPipeline;
class LoggingProvider;
class AudioService;
struct BusSlider;
class FrameDriver;
class RuntimeFrameLoop;
class SdlWindow;
class World;

namespace EngineConsoleBuiltins
{
    void RegisterLoggingCVars(ConsoleRegistry& registry, LoggingProvider& logging);

    // Keeps `config`: console.pause_on_open writes it while the process runs.
    void RegisterConsoleCVars(ConsoleRegistry& registry,
                              DebugService& debug,
                              EngineConsoleConfig& config);

    // debug.ui.scale as it stands, for ChooseDebugUiScale.
    [[nodiscard]] int ReadDebugUiScale(const ConsoleRegistry& registry);

    void RegisterRuntimeCVars(ConsoleRegistry& registry,
                              RuntimeFrameLoop& runtimeLoop,
                              EngineRuntimeConfig& runtimeConfig);

    void RegisterFramePacingCVars(ConsoleRegistry& registry,
                                  EngineRuntimeConfig& runtimeConfig,
                                  std::unique_ptr<FrameDriver>& frameDriver);

    // Bounded-run, frame-tracing and frame-delay controls. Each is inert at its
    // default (0 frames, empty path, 0 ms), so they stay out of the profiling
    // gate and exist in every build.
    void RegisterRunControlCVars(ConsoleRegistry& registry,
                                 std::uint64_t& exitAfterFrames,
                                 std::string& frameTraceOutput,
                                 double& frameDelayMs,
                                 std::uint64_t& frameDelayPeriod);

    // The setting a bus's slider writes.
    [[nodiscard]] std::string BusVolumeCVar(const BusSlider& slider);

    // The settings a player changes, as opposed to the knobs a developer does.
    //
    // Each is registered only where the thing behind it exists: a headless host
    // has no window and gets no display mode, a host with playback disabled
    // gets no volume. A settings screen presents the rows whose cvars are
    // registered, so what a host cannot do simply is not offered rather than
    // being offered and refusing.
    //
    // `world` may be null before one exists; the look setting is then skipped.
    void RegisterPlayerSettingCVars(ConsoleRegistry& registry,
                                    AudioService* audio,
                                    SdlWindow* window,
                                    World* world);

    void RegisterHostCommands(ConsoleService& console,
                              std::function<void()> quitHandler);

    // Commands that reach into the render pipeline; registered by the engine
    // once the pipeline exists.
    void RegisterRenderCommands(ConsoleRegistry& registry,
                                DefaultRenderPipeline& pipeline);

    // The render.shadow.* budget cvars with their registration clamps applied;
    // the game pipeline and the editor preview read the same budgets so the
    // editor's readout predicts the game's arbitration. A null registry yields
    // the registered defaults.
    [[nodiscard]] ShadowResidencyBudgets ReadShadowResidencyBudgets(
        const ConsoleRegistry* registry);

    // render.reflections.faces_per_frame, for the game and for Kyusu.
    [[nodiscard]] std::uint32_t ReadReflectionFacesPerFrame(const ConsoleRegistry* registry);

    // render.profile.mode: writes the parsed mode into `pendingMode`; the
    // engine's frame latch applies it at the top of the next extract phase.
    // Registered only when render profiling is compiled in.
    void RegisterProfilingCVars(ConsoleRegistry& registry,
                                RenderProfileMode& pendingMode);

    // WriteRenderCapture and RegisterCaptureCommands are defined only when render profiling is compiled in.

    // Serialize the buffered capture to `path` (CSV when it ends in .csv, else a
    // schema-versioned JSON envelope with a snapshot of `registry`'s cvars) and
    // write it. Returns false on I/O failure; on success sets *bytesWritten when
    // non-null. Shared by render.capture.write and the render.capture.output
    // shutdown flush so both paths serialize identically.
    [[nodiscard]] bool WriteRenderCapture(const RenderCapture& capture,
                                          ConsoleRegistry& registry,
                                          const std::string& path,
                                          std::size_t* bytesWritten);

    // render.capture.start [n] / stop / write <path>. Arming gates on the
    // PENDING mode so a launch line can set the mode and arm in one breath;
    // records only append once the latch makes Capture active. Write
    // serializes whatever is buffered (JSON, or CSV when the path ends in
    // .csv) with a cvar snapshot. render.capture.output <path> stores a path the
    // engine flushes to at shutdown (the headless equivalent of write).
    void RegisterCaptureCommands(ConsoleRegistry& registry,
                                 RenderCapture& capture,
                                 const RenderProfileMode& pendingMode,
                                 std::string& captureOutput);

    ConsoleResult ApplyConfigAssignments(ConsoleService& console,
                                         const EngineConsoleConfig& config);
}
