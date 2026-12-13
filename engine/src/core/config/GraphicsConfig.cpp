#include <core/config/GraphicsConfig.h>

#include <limits>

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
            error = std::string("graphics config: '") + a + "' must be a boolean";
            return false;
        }
        out = value->AsBool();
        return true;
    }

    bool ReadI32Either(const JsonValue& root,
                       const char* a,
                       const char* b,
                       int32_t& out,
                       std::string& error)
    {
        const JsonValue* value = FindEither(root, a, b);
        if (!value)
            return true;
        if (!value->IsNumber())
        {
            error = std::string("graphics config: '") + a + "' must be a number";
            return false;
        }

        const double number = value->AsNumber();
        const int32_t converted = static_cast<int32_t>(number);
        if (number < static_cast<double>(std::numeric_limits<int32_t>::min())
            || number > static_cast<double>(std::numeric_limits<int32_t>::max())
            || static_cast<double>(converted) != number)
        {
            error = std::string("graphics config: '") + a + "' must be an integer";
            return false;
        }

        out = converted;
        return true;
    }

    bool ReadU64Either(const JsonValue& root,
                       const char* a,
                       const char* b,
                       uint64_t& out,
                       std::string& error,
                       uint64_t minValue)
    {
        const JsonValue* value = FindEither(root, a, b);
        if (!value)
            return true;
        if (!value->IsNumber())
        {
            error = std::string("graphics config: '") + a + "' must be a number";
            return false;
        }

        const double number = value->AsNumber();
        const uint64_t converted = static_cast<uint64_t>(number);
        if (number < static_cast<double>(minValue)
            || number > 9007199254740992.0
            || static_cast<double>(converted) != number)
        {
            error = std::string("graphics config: '") + a
                  + "' must be an unsigned integer";
            return false;
        }

        out = converted;
        return true;
    }

    bool ReadU32Either(const JsonValue& root,
                       const char* a,
                       const char* b,
                       uint32_t& out,
                       std::string& error,
                       uint32_t minValue)
    {
        const JsonValue* value = FindEither(root, a, b);
        if (!value)
            return true;
        if (!value->IsNumber())
        {
            error = std::string("graphics config: '") + a + "' must be a number";
            return false;
        }

        const double number = value->AsNumber();
        if (number < static_cast<double>(minValue)
            || number > static_cast<double>(std::numeric_limits<uint32_t>::max()))
        {
            error = std::string("graphics config: '") + a + "' must be an unsigned integer";
            return false;
        }

        const uint32_t converted = static_cast<uint32_t>(number);
        if (static_cast<double>(converted) != number)
        {
            error = std::string("graphics config: '") + a + "' must be an unsigned integer";
            return false;
        }

        out = converted;
        return true;
    }
}

std::optional<EngineGraphicsConfig> DeserializeGraphicsConfig(
    const JsonValue& root,
    GraphicsConfigError* error)
{
    if (!root.IsObject())
    {
        if (error) error->Message = "graphics config: root must be a JSON object";
        return std::nullopt;
    }

    EngineGraphicsConfig config;
    std::string sectionError;

    if (!ReadU32Either(root, "framesInFlight", "frames_in_flight",
            config.FramesInFlight, sectionError, 1)
        || !ReadBoolEither(root, "enableValidation", "enable_validation",
            config.EnableValidation, sectionError)
        || !ReadI32Either(root, "deviceIndex", "device_index",
            config.DeviceIndex, sectionError)
        || !ReadBoolEither(root, "clipDistance", "clip_distance",
            config.ClipDistance, sectionError)
        || !ReadU64Either(root, "frameScratchBytesPerFrame",
            "frame_scratch_bytes_per_frame",
            config.FrameScratchBytesPerFrame, sectionError, 1)
        || !ReadU64Either(root, "scratchViewFloorBytes", "scratch_view_floor_bytes",
            config.ScratchViewFloorBytes, sectionError, 0)
        || !ReadU64Either(root, "scratchWorldFloorBytes", "scratch_world_floor_bytes",
            config.ScratchWorldFloorBytes, sectionError, 0)
        || !ReadU64Either(root, "scratchUiFloorBytes", "scratch_ui_floor_bytes",
            config.ScratchUiFloorBytes, sectionError, 0)
        || !ReadU64Either(root, "scratchSkinningFloorBytes", "scratch_skinning_floor_bytes",
            config.ScratchSkinningFloorBytes, sectionError, 0)
        || !ReadU64Either(root, "scratchSkinningCapBytes", "scratch_skinning_cap_bytes",
            config.ScratchSkinningCapBytes, sectionError, 0)
        || !ReadU32Either(root, "skinnedPoseDispatchesPerFrame", "skinned_pose_dispatches_per_frame",
            config.SkinnedPoseDispatchesPerFrame, sectionError, 0)
        || !ReadBoolEither(root, "validateSynchronization", "validate_synchronization",
            config.ValidateSynchronization, sectionError)
        || !ReadBoolEither(root, "validateGpuAssisted", "validate_gpu_assisted",
            config.ValidateGpuAssisted, sectionError)
        || !ReadBoolEither(root, "validateBestPractices", "validate_best_practices",
            config.ValidateBestPractices, sectionError))
    {
        if (error) error->Message = sectionError;
        return std::nullopt;
    }

    return config;
}
