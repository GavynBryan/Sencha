#include <physics/CollisionProfileDeclarations.h>

#include <core/metadata/DataSchemaFields.h>
#include <physics/CollisionProfiles.h>

#include <algorithm>
#include <format>
#include <memory>

namespace
{
DataSchema MakeSchema()
{
    using namespace DataField;
    const DataFieldSchema channel = Field("channel", DataFieldKind::String, "Channel", {});
    DataFieldSchema channels = ArrayOf("channels", "Channels",
                                       "Kinds of thing that collide, beyond the engine's World, Prop, Character, "
                                       "Shot and Sight. A game has 24.",
                                       channel);
    DataFieldSchema profiles = ArrayOf(
        "profiles", "Profiles", {},
        Record("profile", "Profile", {},
               { Field("key", DataFieldKind::StableKey, "Key", {}, false),
                 Field("name", DataFieldKind::String, "Name",
                       "What a collider or character names, e.g. Player Clip."),
                 ArrayOf("is", "Is", "The channels it is on.", channel, true),
                 ArrayOf("meets", "Meets",
                         "The channels it responds to. Two meet when each is on a channel the other meets.", channel,
                         true) }));
    profiles.Editor.Widget = "cards";
    profiles.Editor.TitleKey = "name";

    DataSchema schema;
    schema.TypeName = std::string(kCollisionProfileDeclarationsType);
    schema.DisplayName = "Collision profiles";
    schema.Description = "Collision channels and the named profiles colliders and characters choose from.";
    schema.Root.Kind = DataFieldKind::Record;
    schema.Root.Children.push_back(std::move(channels));
    schema.Root.Children.push_back(std::move(profiles));
    return schema;
}

// Empty on success, else why, at `path`.
std::string ReadNames(const JsonValue* list, std::string_view path, std::vector<std::string>& out)
{
    if (list == nullptr)
        return {};
    if (!list->IsArray())
        return std::format("{} A list of channel names.", path);
    for (std::size_t i = 0; i < list->AsArray().size(); ++i)
    {
        const JsonValue& name = list->AsArray()[i];
        if (!name.IsString() || name.AsString().empty())
            return std::format("{}[{}] A channel is a name.", path, i);
        if (std::ranges::find(out, name.AsString()) != out.end())
            return std::format("{}[{}] '{}' is named twice.", path, i, name.AsString());
        out.push_back(name.AsString());
    }
    return {};
}

std::string ReadProfile(const JsonValue& entry, std::size_t index, CollisionProfileDeclarations& value)
{
    const std::string path = std::format("$.data.profiles[{}]", index);
    const JsonValue* name = entry.IsObject() ? entry.Find("name") : nullptr;
    if (name == nullptr || !name->IsString() || name->AsString().empty())
        return std::format("{}.name A profile needs a name.", path);
    if (std::ranges::find(value.Profiles, name->AsString(), &CollisionProfileDeclaration::Name)
        != value.Profiles.end())
        return std::format("{}.name '{}' is declared twice.", path, name->AsString());
    if (entry.Find("is") == nullptr || entry.Find("meets") == nullptr)
        return std::format("{} '{}' needs both 'is' and 'meets'.", path, name->AsString());
    CollisionProfileDeclaration profile{ .Name = name->AsString(), .Is = {}, .Meets = {} };
    std::string error = ReadNames(entry.Find("is"), path + ".is", profile.Is);
    if (error.empty())
        error = ReadNames(entry.Find("meets"), path + ".meets", profile.Meets);
    value.Profiles.push_back(std::move(profile));
    return error;
}

DataAssetCompileResult Compile(const JsonValue& data)
{
    auto value = std::make_shared<CollisionProfileDeclarations>();
    if (std::string error = ReadNames(data.Find("channels"), "$.data.channels", value->Channels); !error.empty())
        return { {}, {}, std::move(error) };
    const JsonValue* profiles = data.Find("profiles");
    if (profiles != nullptr && !profiles->IsArray())
        return { {}, {}, "$.data.profiles A list of profiles." };
    for (std::size_t i = 0; profiles != nullptr && i < profiles->AsArray().size(); ++i)
        if (std::string error = ReadProfile(profiles->AsArray()[i], i, *value); !error.empty())
            return { {}, {}, std::move(error) };
    return { std::move(value), {}, {} };
}
} // namespace

void RegisterCollisionProfileDeclarations(DataAssetTypeRegistry& types, DataSchemaRegistry& schemas)
{
    if (!types.Register({ std::string(kCollisionProfileDeclarationsType), 1, Compile }))
        return;
    if (!schemas.Register(MakeSchema()))
        (void)types.Unregister(kCollisionProfileDeclarationsType);
}

void DeclareCollisionProfiles(const CollisionProfileDeclarations& declarations, CollisionProfiles& profiles,
                              std::vector<std::string>& errors)
{
    std::string refusal;
    for (const std::string& channel : declarations.Channels)
        if (!profiles.AddChannel(channel, refusal))
            errors.push_back(refusal);
    for (const CollisionProfileDeclaration& profile : declarations.Profiles)
        if (!profiles.AddProfile(profile.Name, profile.Is, profile.Meets, refusal))
            errors.push_back(refusal);
}
