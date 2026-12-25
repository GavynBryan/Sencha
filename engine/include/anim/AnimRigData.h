#pragma once

#include <anim/AnimTypes.h>
#include <assets/data/DataAssetTypeRegistry.h>
#include <core/metadata/DataSchema.h>
#include <math/geometry/3d/Transform3d.h>

#include <string>
#include <string_view>
#include <vector>

inline constexpr std::string_view kAnimRigType = "animation.rig";
// The type of what AnatomyPath names. What it holds is read above anim/, which knows no physics.
inline constexpr std::string_view kAnimRigAnatomyType = "anatomy";

enum class AnimLayerMode : std::uint8_t
{
    Override,
    Additive,
};

// What an additive layer's pose is measured from: its content's first frame, or
// the skeleton's bind pose, which lets a single-frame pose (a lean) add itself.
enum class AnimAdditiveReference : std::uint8_t
{
    FirstFrame,
    Bind,
};

// Applied in order to a mask that starts empty: a joint by skeleton name, with or
// without its subtree, added or excluded.
struct AnimMaskOp
{
    std::string Joint;
    bool Exclude = false;
    bool Subtree = true;
};

struct AnimRigLayer
{
    // A gameplay tag naming the layer: Anim.Layer.Base, Anim.Layer.Upper.
    std::string Name;
    AnimLayerMode Mode = AnimLayerMode::Override;
    AnimAdditiveReference Reference = AnimAdditiveReference::FirstFrame;
    // Constant weight; a weight rule in the selector replaces it.
    float Weight = 1.0f;
    // Empty makes the layer request-keyed: the newest request claiming it names the behavior.
    std::string SelectorPath;
    // The behavior played when nothing is selected or requested.
    std::string Idle;
    // Empty leaves the layer unmasked. The first layer may not be masked, since the
    // others compose onto it.
    std::vector<AnimMaskOp> Mask;
    // Request-keyed by what this machine presents (anim.present) rather than by what
    // the simulation asks for, so it may not move a body or fire a gameplay event.
    bool Presentation = false;
};

// A selector bound to an extension point selectors expose, so a game or mod adds
// rules without editing the selector that declares the point.
struct AnimRigExtension
{
    std::string Name;
    std::string SelectorPath;
};

// Short enough for a component to hold a socket's name as fixed inline text.
inline constexpr std::size_t kAnimSocketNameMaxLength = 31;

// A named place on the skeleton: a joint, and an offset in that joint's space.
struct AnimRigSocket
{
    std::string Name;
    std::string Joint;
    Transform3f Offset;
};

struct AnimRigData
{
    std::string SkeletonPath;
    std::string AnatomyPath;
    std::string FactSchemaPath;
    std::string RequestSchemaPath;
    AnimFactCapacity FactCapacity = AnimFactCapacity::Small;
    std::vector<AnimRigLayer> Layers;
    // A later set adds behaviors or overrides an earlier set's policy by tag.
    std::vector<std::string> BehaviorSetPaths;
    // The base map first, then overlays.
    std::vector<std::string> SlotMapPaths;
    // Bindings the rig's events name. Two declaring one key conflict; neither overrides.
    std::vector<std::string> BindingSetPaths;
    // A later asset replaces an earlier one's policy for the same pair.
    std::vector<std::string> BlendOverridePaths;
    std::vector<AnimRigExtension> Extensions;
    std::vector<AnimRigSocket> Sockets;

    [[nodiscard]] bool HasFacts() const { return !FactSchemaPath.empty(); }
};

void RegisterAnimRigData(DataAssetTypeRegistry& types, DataSchemaRegistry& schemas);
void UnregisterAnimRigData(DataAssetTypeRegistry& types, DataSchemaRegistry& schemas);
