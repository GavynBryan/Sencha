#include <anim/AnimRigData.h>

#include <anim/AnimBlendOverrides.h>

#include <core/metadata/DataSchemaFields.h>

#include <anim/AnimBehaviorSet.h>
#include <anim/AnimFactSchema.h>
#include <anim/AnimRequestSchema.h>
#include <anim/AnimSelectorData.h>
#include <anim/AnimSlotMapData.h>
#include <authored/VerbBindingData.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <math/VecJson.h>

#include <algorithm>
#include <format>
#include <memory>
#include <utility>

namespace
{
    using DataField::DataRef;
    using DataField::Field;

    DataSchema MakeSchema()
    {
        DataFieldSchema skeleton = Field("skeleton", DataFieldKind::AssetRef, "Skeleton",
                                         "The joint hierarchy this rig poses.", false);
        skeleton.Reference.AssetTypeFilter = AssetType::Skeleton;

        DataFieldSchema capacity = Field("fact_capacity", DataFieldKind::Enum, "Fact storage",
                                         "Small holds 16 slots, Large 64.", false);
        capacity.Default = std::string("small");
        capacity.EnumChoices = { { "small", "Small (16)", "Simple-tier entities" },
                                 { "large", "Large (64)", "Character-tier entities" } };

        DataFieldSchema layer = Field({}, DataFieldKind::Record, "Layer", {}, true);
        layer.Children.push_back(Field("name", DataFieldKind::GameplayTag, "Name",
                                       "The layer's tag, e.g. Anim.Layer.Base.", true));
        DataFieldSchema mode = Field("mode", DataFieldKind::Enum, "Mode",
                                     "How the layer composes over those below it.", false);
        mode.Default = std::string("override");
        mode.EnumChoices = { { "override", "Override", "Replaces the pose under its mask" },
                             { "additive", "Additive", "Adds onto the pose under its mask" } };
        layer.Children.push_back(std::move(mode));
        DataFieldSchema reference = Field("reference", DataFieldKind::Enum, "Measured from",
                                          "What an additive layer's pose adds the difference from.", false);
        reference.Default = std::string("first_frame");
        reference.EnumChoices = { { "first_frame", "First frame", "Its content's first frame" },
                                  { "bind", "Bind pose", "The skeleton's bind pose, so a single-frame pose adds itself" } };
        layer.Children.push_back(std::move(reference));
        DataFieldSchema weight = Field("weight", DataFieldKind::Float, "Weight",
                                       "Constant weight.", false);
        weight.Default = 1.0;
        weight.Numeric.Minimum = 0.0;
        weight.Numeric.Maximum = 1.0;
        layer.Children.push_back(std::move(weight));
        layer.Children.push_back(DataRef("selector", "Selector",
                                         "Chooses the layer's behavior. None makes it request-keyed.",
                                         kAnimSelectorType));
        layer.Children.push_back(Field("idle", DataFieldKind::GameplayTag, "Idle behavior",
                                       "Played when nothing is selected or requested.", false));
        DataFieldSchema presentation =
            Field("presentation", DataFieldKind::Bool, "Presentation",
                  "Plays only what this machine presents (anim.present): a reaction no body or gameplay "
                  "event depends on. Request-keyed, with no root motion or gameplay events.",
                  false);
        presentation.Default = false;
        layer.Children.push_back(std::move(presentation));
        DataFieldSchema maskOp = Field({}, DataFieldKind::Record, "Mask step", {}, true);
        maskOp.Children.push_back(Field("joint", DataFieldKind::String, "Joint",
                                        "A joint of the rig's skeleton, by name.", true));
        maskOp.Children.push_back(Field("exclude", DataFieldKind::Bool, "Exclude",
                                        "Takes the joints out of the mask instead of adding them.", false));
        DataFieldSchema subtree = Field("subtree", DataFieldKind::Bool, "With subtree",
                                        "Applies to every joint below this one too.", false);
        subtree.Default = true;
        maskOp.Children.push_back(std::move(subtree));
        DataFieldSchema mask = Field("mask", DataFieldKind::Array, "Bone mask",
                                     "Steps applied in order to an empty set. None leaves the layer unmasked.",
                                     false);
        mask.Children.push_back(std::move(maskOp));
        layer.Children.push_back(std::move(mask));
        DataFieldSchema layers = Field("layers", DataFieldKind::Array, "Layers",
                                       "Composed in order, at most eight.", true);
        layers.Editor.Widget = "cards";
        layers.Editor.TitleKey = "name";
        layers.Children.push_back(std::move(layer));

        DataFieldSchema socket = Field({}, DataFieldKind::Record, "Socket", {}, true);
        socket.Children.push_back(Field("name", DataFieldKind::String, "Name",
                                        "What attachments name this socket by, e.g. hand_r.", true));
        socket.Children.push_back(Field("joint", DataFieldKind::String, "Joint",
                                        "A joint of the rig's skeleton, by name.", true));
        socket.Children.push_back(DataField::Vector("position", "Offset",
                                                    "Metres from the joint, in the joint's space.", 3, false));
        socket.Children.push_back(DataField::Vector("rotation", "Turn",
                                                    "Pitch, yaw and roll from the joint, in degrees.", 3, false));
        DataFieldSchema sockets = Field("sockets", DataFieldKind::Array, "Sockets",
                                        "Named places on the skeleton that things attach to.", false);
        sockets.Editor.Widget = "cards";
        sockets.Editor.TitleKey = "name";
        sockets.MergeKey = "name";
        sockets.Children.push_back(std::move(socket));

        DataSchema schema;
        schema.TypeName = std::string(kAnimRigType);
        schema.DisplayName = "Animation rig";
        schema.Description = "What one kind of animated entity reads, stores and composes.";
        schema.Root.Kind = DataFieldKind::Record;
        schema.Root.Children = {
            std::move(skeleton),
            DataRef("anatomy", "Anatomy", "The parts a shot strikes. None leaves the character its capsule.",
                    kAnimRigAnatomyType),
            DataRef("facts", "Fact schema", "The facts this rig's rules read. None makes a Prop rig.",
                    kAnimFactSchemaType),
            DataRef("requests", "Request schema", "The intents and params requests may carry.",
                    kAnimRequestSchemaType),
            std::move(capacity),
            std::move(layers),
            std::move(sockets),
            DataField::ArrayOf("behaviors", "Behavior sets",
                                "In order; a later set overrides an earlier one by tag.",
                                DataRef({}, "Behavior set", {}, kAnimBehaviorSetType, true)),
            DataField::ArrayOf("slot_maps", "Slot maps", "The base map first, then overlays.",
                                DataRef({}, "Slot map", {}, kAnimSlotMapType, true)),
            DataField::ArrayOf("blend_overrides", "Blend overrides",
                                "Pairwise blend policies, in order; a later asset replaces an earlier pair.",
                                DataRef({}, "Blend overrides", {}, kAnimBlendOverridesType, true)),
            DataField::ArrayOf("bindings", "Event bindings",
                                "The authored bindings this rig's events name, in order.",
                                DataRef({}, "Bindings", {}, kVerbBindingsTypeName, true)),
            DataField::ArrayOf("extensions", "Extension bindings",
                                "Selectors bound to the extension points rules expose.",
                                DataField::Record({}, "Extension", {},
                                    {
                                        Field("name", DataFieldKind::String, "Name",
                                              "The extension point's name.", true),
                                        DataRef("selector", "Selector", "The rules it contributes.",
                                                kAnimSelectorType, true),
                                    })),
        };
        return schema;
    }

    // Empty where the rig names none.
    std::string ReadReference(const JsonValue& data, std::string_view key, AssetType type, DataAssetCompileResult& result)
    {
        std::string path(data.TextOr(key));
        if (!path.empty())
            result.Dependencies.push_back(AssetRef{ type, path });
        return path;
    }

    DataAssetCompileResult Compile(const JsonValue& data)
    {
        DataAssetCompileResult result;
        auto rig = std::make_shared<AnimRigData>();

        rig->SkeletonPath = ReadReference(data, "skeleton", AssetType::Skeleton, result);
        rig->AnatomyPath = ReadReference(data, "anatomy", AssetType::Data, result);
        // A character with a fault in what shots strike still moves.
        if (!rig->AnatomyPath.empty())
            result.OptionalDependencies.push_back(result.Dependencies.back());
        rig->FactSchemaPath = ReadReference(data, "facts", AssetType::Data, result);
        rig->RequestSchemaPath = ReadReference(data, "requests", AssetType::Data, result);

        if (const JsonValue* capacity = data.Find("fact_capacity"))
            rig->FactCapacity = capacity->AsString() == "large" ? AnimFactCapacity::Large
                                                                : AnimFactCapacity::Small;

        const JsonValue::Array& layers = data.Find("layers")->AsArray();
        if (layers.empty())
        {
            result.Error = "$.data.layers A rig composes at least one layer.";
            return result;
        }
        if (layers.size() > kAnimMaxLayers)
        {
            result.Error = std::format("$.data.layers A rig has at most {} layers.", kAnimMaxLayers);
            return result;
        }

        // Syntax only: the tag's id is the World's, resolved when the rig binds.
        GameplayTagRegistry tagSyntax;
        for (std::size_t i = 0; i < layers.size(); ++i)
        {
            const std::string path = std::format("$.data.layers[{}]", i);
            AnimRigLayer layer;
            layer.Name = layers[i].Find("name")->AsString();
            GameplayTagError error;
            if (!tagSyntax.RegisterTag(layer.Name, &error))
            {
                result.Error = path + ".name " + error.Message;
                return result;
            }
            if (std::any_of(rig->Layers.begin(), rig->Layers.end(),
                            [&](const AnimRigLayer& other) { return other.Name == layer.Name; }))
            {
                result.Error = path + ".name Two layers share a name.";
                return result;
            }
            if (const JsonValue* mode = layers[i].Find("mode"))
                layer.Mode = mode->AsString() == "additive" ? AnimLayerMode::Additive
                                                            : AnimLayerMode::Override;
            if (const JsonValue* reference = layers[i].Find("reference"); reference != nullptr && reference->IsString())
            {
                layer.Reference = reference->AsString() == "bind" ? AnimAdditiveReference::Bind
                                                                  : AnimAdditiveReference::FirstFrame;
                if (layer.Mode != AnimLayerMode::Additive && layer.Reference != AnimAdditiveReference::FirstFrame)
                {
                    result.Error = path + ".reference Only an additive layer is measured from a reference.";
                    return result;
                }
            }
            if (const JsonValue* weight = layers[i].Find("weight"))
                layer.Weight = static_cast<float>(weight->AsNumber());
            if (const JsonValue* presentation = layers[i].Find("presentation");
                presentation != nullptr && presentation->IsBool())
                layer.Presentation = presentation->AsBool();
            if (const JsonValue* selector = layers[i].Find("selector");
                selector != nullptr && selector->IsString() && !selector->AsString().empty())
            {
                layer.SelectorPath = selector->AsString();
                result.Dependencies.push_back(AssetRef{ AssetType::Data, layer.SelectorPath });
            }
            if (const JsonValue* idle = layers[i].Find("idle"); idle != nullptr && idle->IsString())
            {
                layer.Idle = idle->AsString();
                if (!layer.Idle.empty() && !tagSyntax.RegisterTag(layer.Idle, &error))
                {
                    result.Error = path + ".idle " + error.Message;
                    return result;
                }
            }
            if (const JsonValue* mask = layers[i].Find("mask"); mask != nullptr && mask->IsArray())
            {
                for (std::size_t m = 0; m < mask->AsArray().size(); ++m)
                {
                    const JsonValue& step = mask->AsArray()[m];
                    AnimMaskOp op;
                    if (const JsonValue* joint = step.Find("joint"); joint != nullptr && joint->IsString())
                        op.Joint = joint->AsString();
                    if (op.Joint.empty())
                    {
                        result.Error = std::format("{}.mask[{}].joint A mask step names a joint.", path, m);
                        return result;
                    }
                    if (const JsonValue* exclude = step.Find("exclude"); exclude != nullptr && exclude->IsBool())
                        op.Exclude = exclude->AsBool();
                    if (const JsonValue* subtree = step.Find("subtree"); subtree != nullptr && subtree->IsBool())
                        op.Subtree = subtree->AsBool();
                    layer.Mask.push_back(std::move(op));
                }
            }
            rig->Layers.push_back(std::move(layer));
        }

        const auto paths = [&](std::string_view key, std::vector<std::string>& out) {
            if (const JsonValue* list = data.Find(key); list != nullptr && list->IsArray())
            {
                for (const JsonValue& path : list->AsArray())
                {
                    out.push_back(path.AsString());
                    result.Dependencies.push_back(AssetRef{ AssetType::Data, out.back() });
                }
            }
        };
        paths("behaviors", rig->BehaviorSetPaths);
        paths("slot_maps", rig->SlotMapPaths);
        paths("bindings", rig->BindingSetPaths);
        paths("blend_overrides", rig->BlendOverridePaths);

        if (const JsonValue* extensions = data.Find("extensions"); extensions != nullptr && extensions->IsArray())
        {
            for (std::size_t i = 0; i < extensions->AsArray().size(); ++i)
            {
                const JsonValue& entry = extensions->AsArray()[i];
                AnimRigExtension extension{ entry.Find("name")->AsString(),
                                            entry.Find("selector")->AsString() };
                if (std::any_of(rig->Extensions.begin(), rig->Extensions.end(),
                                [&](const AnimRigExtension& other) { return other.Name == extension.Name; }))
                {
                    result.Error = std::format("$.data.extensions[{}].name '{}' is bound twice.", i,
                                               extension.Name);
                    return result;
                }
                result.Dependencies.push_back(AssetRef{ AssetType::Data, extension.SelectorPath });
                rig->Extensions.push_back(std::move(extension));
            }
        }

        if (const JsonValue* sockets = data.Find("sockets"); sockets != nullptr && sockets->IsArray())
        {
            for (std::size_t i = 0; i < sockets->AsArray().size(); ++i)
            {
                const JsonValue& entry = sockets->AsArray()[i];
                const std::string path = std::format("$.data.sockets[{}]", i);
                AnimRigSocket socket{ entry.Find("name")->AsString(), entry.Find("joint")->AsString(), {} };
                if (socket.Name.empty() || socket.Name.size() > kAnimSocketNameMaxLength)
                {
                    result.Error = std::format("{}.name A socket's name is 1 to {} characters.", path,
                                               kAnimSocketNameMaxLength);
                    return result;
                }
                if (std::any_of(rig->Sockets.begin(), rig->Sockets.end(),
                                [&](const AnimRigSocket& other) { return other.Name == socket.Name; }))
                {
                    result.Error = std::format("{}.name Two sockets are named '{}'.", path, socket.Name);
                    return result;
                }
                if (socket.Joint.empty())
                {
                    result.Error = path + ".joint A socket names a joint.";
                    return result;
                }
                if (const JsonValue* value = entry.Find("position"))
                    socket.Offset.Position = ReadVec3(*value);
                if (const JsonValue* value = entry.Find("rotation"))
                {
                    socket.Offset.Rotation = Quat<float>::FromPitchYawRollDegrees(ReadVec3(*value));
                }
                rig->Sockets.push_back(std::move(socket));
            }
        }

        result.Value = std::move(rig);
        return result;
    }
}

void RegisterAnimRigData(DataAssetTypeRegistry& types, DataSchemaRegistry& schemas)
{
    if (!types.Register({ std::string(kAnimRigType), 1, Compile }))
        return;
    if (!schemas.Register(MakeSchema()))
        (void)types.Unregister(kAnimRigType);
}

void UnregisterAnimRigData(DataAssetTypeRegistry& types, DataSchemaRegistry& schemas)
{
    if (types.Unregister(kAnimRigType))
        (void)schemas.Unregister(kAnimRigType);
}
