#include <core/config/RuntimeConfig.h>

#include <cmath>

namespace
{
    const JsonValue* FindEither(const JsonValue& root, const char* a, const char* b)
    {
        if (const JsonValue* value = root.Find(a))
            return value;
        return root.Find(b);
    }

    bool ReadBoolEither(const JsonValue& root,
                        const char* a,
                        const char* b,
                        bool& out,
                        std::string& error)
    {
        const JsonValue* value = FindEither(root, a, b);
        if (!value)
            return true;
        if (!value->IsBool())
        {
            error = std::string("runtime config: '") + a + "' must be a boolean";
            return false;
        }
        out = value->AsBool();
        return true;
    }

    bool ReadDoubleEither(const JsonValue& root,
                          const char* a,
                          const char* b,
                          double& out,
                          std::string& error)
    {
        const JsonValue* value = FindEither(root, a, b);
        if (!value)
            return true;
        if (!value->IsNumber())
        {
            error = std::string("runtime config: '") + a + "' must be a number";
            return false;
        }
        out = value->AsNumber();
        return true;
    }

    bool ReadStringListEither(const JsonValue& root,
                              const char* a,
                              const char* b,
                              std::vector<std::string>& out,
                              std::string& error)
    {
        const JsonValue* value = FindEither(root, a, b);
        if (!value)
            return true;
        if (!value->IsArray())
        {
            error = std::string("runtime config: '") + a + "' must be an array of strings";
            return false;
        }
        std::vector<std::string> roots;
        for (const JsonValue& item : value->AsArray())
        {
            if (!item.IsString())
            {
                error = std::string("runtime config: '") + a + "' must be an array of strings";
                return false;
            }
            roots.push_back(item.AsString());
        }
        out = std::move(roots);
        return true;
    }

    bool ReadIntEither(const JsonValue& root,
                       const char* a,
                       const char* b,
                       int& out,
                       std::string& error)
    {
        const JsonValue* value = FindEither(root, a, b);
        if (!value)
            return true;
        if (!value->IsNumber())
        {
            error = std::string("runtime config: '") + a + "' must be a number";
            return false;
        }
        const double number = value->AsNumber();
        if (!std::isfinite(number) || number != std::floor(number))
        {
            error = std::string("runtime config: '") + a + "' must be an integer";
            return false;
        }
        out = static_cast<int>(number);
        return true;
    }
}

std::optional<EngineRuntimeConfig> DeserializeRuntimeConfig(
    const JsonValue& root,
    RuntimeConfigError* error)
{
    if (!root.IsObject())
    {
        if (error) error->Message = "runtime config: root must be a JSON object";
        return std::nullopt;
    }

    EngineRuntimeConfig config;
    std::string sectionError;

    if (!ReadDoubleEither(root, "fixedTickRate", "fixed_tick_rate",
            config.FixedTickRate, sectionError)
        || !ReadDoubleEither(root, "targetFps", "target_fps",
            config.TargetFps, sectionError)
        || !ReadDoubleEither(root, "resizeSettleSeconds", "resize_settle_seconds",
            config.ResizeSettleSeconds, sectionError)
        || !ReadIntEither(root, "maxFixedTicksPerFrame", "max_fixed_ticks_per_frame",
            config.MaxFixedTicksPerFrame, sectionError)
        || !ReadDoubleEither(root, "maxFrameWallDeltaSeconds", "max_frame_wall_delta_seconds",
            config.MaxFrameWallDeltaSeconds, sectionError)
        || !ReadDoubleEither(root, "asyncCommitBudgetMs", "async_commit_budget_ms",
            config.AsyncCommitBudgetMs, sectionError)
        || !ReadIntEither(root, "jobWorkerCount", "job_worker_count",
            config.JobWorkerCount, sectionError)
        || !ReadIntEither(root, "asyncTaskThreadCount", "async_task_thread_count",
            config.AsyncTaskThreadCount, sectionError)
        || !ReadIntEither(root, "streamingHopCount", "streaming_hop_count",
            config.StreamingHopCount, sectionError)
        || !ReadDoubleEither(root, "streamingLingerSeconds", "streaming_linger_seconds",
            config.StreamingLingerSeconds, sectionError)
        || !ReadIntEither(root, "streamingResidentZoneCap", "streaming_resident_zone_cap",
            config.StreamingResidentZoneCap, sectionError)
        || !ReadBoolEither(root, "streamingNeighborVisible", "streaming_neighbor_visible",
            config.StreamingNeighborVisible, sectionError)
        || !ReadBoolEither(root, "streamingNeighborPhysics", "streaming_neighbor_physics",
            config.StreamingNeighborPhysics, sectionError)
        || !ReadIntEither(root, "streamingNeighborLogicHops", "streaming_neighbor_logic_hops",
            config.StreamingNeighborLogicHops, sectionError)
        || !ReadDoubleEither(root, "streamingRadius", "streaming_radius",
            config.StreamingRadius, sectionError)
        || !ReadBoolEither(root, "hasLocalPlayer", "has_local_player",
            config.HasLocalPlayer, sectionError)
        || !ReadBoolEither(root, "applicationShell", "application_shell",
            config.ApplicationShell, sectionError)
        || !ReadStringListEither(root, "contentRoots", "content_roots",
            config.ContentRoots, sectionError))
    {
        if (error) error->Message = sectionError;
        return std::nullopt;
    }

    if (!std::isfinite(config.FixedTickRate) || config.FixedTickRate <= 0.0)
    {
        if (error) error->Message = "runtime config: 'fixedTickRate' must be greater than zero";
        return std::nullopt;
    }

    if (config.MaxFixedTicksPerFrame < 1)
    {
        if (error) error->Message = "runtime config: 'maxFixedTicksPerFrame' must be at least one";
        return std::nullopt;
    }

    if (!std::isfinite(config.MaxFrameWallDeltaSeconds) || config.MaxFrameWallDeltaSeconds <= 0.0)
    {
        if (error) error->Message = "runtime config: 'maxFrameWallDeltaSeconds' must be greater than zero";
        return std::nullopt;
    }

    if (!std::isfinite(config.AsyncCommitBudgetMs) || config.AsyncCommitBudgetMs < 0.0)
    {
        if (error) error->Message = "runtime config: 'asyncCommitBudgetMs' must be zero (unbudgeted) or positive";
        return std::nullopt;
    }

    if (config.JobWorkerCount < -1)
    {
        if (error) error->Message = "runtime config: 'jobWorkerCount' must be -1 (auto), 0 (single-threaded), or positive";
        return std::nullopt;
    }

    if (config.AsyncTaskThreadCount < 1)
    {
        if (error) error->Message = "runtime config: 'asyncTaskThreadCount' must be at least 1";
        return std::nullopt;
    }

    if (config.StreamingHopCount < 0)
    {
        if (error) error->Message = "runtime config: 'streamingHopCount' must be zero (focus zone only) or positive";
        return std::nullopt;
    }

    if (!std::isfinite(config.StreamingLingerSeconds) || config.StreamingLingerSeconds < 0.0)
    {
        if (error) error->Message = "runtime config: 'streamingLingerSeconds' must be zero or positive";
        return std::nullopt;
    }

    if (config.StreamingResidentZoneCap < 1)
    {
        if (error) error->Message = "runtime config: 'streamingResidentZoneCap' must be at least 1";
        return std::nullopt;
    }

    if (config.StreamingNeighborLogicHops < 0)
    {
        if (error) error->Message = "runtime config: 'streamingNeighborLogicHops' must be zero (focus zone only) or positive";
        return std::nullopt;
    }

    if (!std::isfinite(config.StreamingRadius) || config.StreamingRadius < 0.0)
    {
        if (error) error->Message = "runtime config: 'streamingRadius' must be zero (graph only) or positive";
        return std::nullopt;
    }

    return config;
}
