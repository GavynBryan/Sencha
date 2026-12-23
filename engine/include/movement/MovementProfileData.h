#pragma once

#include <assets/data/DataAssetHandle.h>
#include <assets/data/DataAssetTypeRegistry.h>
#include <core/metadata/DataSchema.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

enum class MovementSupportCondition : uint8_t
{
    Any,
    None,
    Stable,
    Steep,
};

struct MovementTuningPatch
{
    std::optional<float> MaxSpeed;
    std::optional<float> Acceleration;
    std::optional<float> Friction;
    std::optional<float> StopSpeed;
    std::optional<float> WishSpeedCap;
    std::optional<float> Drag;
    std::optional<float> GravityScale;
    std::optional<float> JumpSpeed;
    std::optional<float> StrideLength;
    std::optional<float> SpeedLimit;
};

struct MovementLayerCondition
{
    std::optional<std::string> Mode;
    MovementSupportCondition Support = MovementSupportCondition::Any;
    std::optional<float> ImmersionAtLeast;
    std::optional<float> SurfaceFrictionAtMost;
    // Whether this tick's movement request asks for a jump. A fact about the
    // request rather than about the body, so it is available while tuning is
    // being resolved -- which is the tick a launch needs different coefficients
    // on, before the body has left the ground and support still reads stable.
    std::optional<bool> Jump;
    std::vector<std::string> AllTags;
    std::vector<std::string> AnyTags;
    std::vector<std::string> NoneTags;
};

struct MovementProfileLayer
{
    // Authored label. Empty means unnamed; authoring and diagnostic surfaces
    // synthesize a label from the condition instead. Never compared or matched
    // against, so it carries no runtime identity.
    std::string Name;
    MovementLayerCondition When;
    MovementTuningPatch Set;
    MovementTuningPatch Scale;
    MovementTuningPatch Add;
    std::string SourcePath;
};

struct MovementModeProfile
{
    std::string Mode;
    std::vector<std::string> SustainAllTags;
    std::vector<std::string> SustainAnyTags;
    std::vector<std::string> SustainNoneTags;
    std::vector<MovementProfileLayer> Layers;
};

// How a character swims. Every fraction is an Immersion: how much of its height is under.
struct SwimTuning
{
    // Swims from here down, whatever it stands on.
    float EnterImmersion = 0.7f;
    // Swims on until it is this shallow.
    float LeaveImmersion = 0.55f;
    // Where it settles at rest while any of it is out. Wholly under it keeps its depth, or sinks
    // if this is over one.
    float FloatImmersion = 0.8f;
    // Metres over the surface of the highest ledge it climbs onto while a jump is held. Reached
    // under the swim mode's gravity, so a profile gives the mode the gravity of the air.
    float ClimbOutHeight = 0.3f;
};

struct CompiledMovementProfile
{
    std::string Name;
    // Absent: the character does not swim, and walks on the bottom.
    std::optional<SwimTuning> Swim;
    std::vector<MovementProfileLayer> Layers;
    std::vector<MovementModeProfile> Modes;
};

// The subtype a movement profile declares in its .sdata envelope. Named here
// so a component field can say which data assets it accepts and a picker can
// offer only those.
inline constexpr std::string_view kMovementProfileTypeName = "movement.profile";

struct MovementProfileHandle
{
    DataAssetHandle Value;

    [[nodiscard]] bool IsValid() const { return Value.IsValid(); }
    bool operator==(const MovementProfileHandle&) const = default;
};

void RegisterMovementProfileData(DataAssetTypeRegistry& types,
                                 DataSchemaRegistry& schemas);
void UnregisterMovementProfileData(DataAssetTypeRegistry& types,
                                   DataSchemaRegistry& schemas);
