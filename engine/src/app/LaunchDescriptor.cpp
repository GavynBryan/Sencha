#include <app/LaunchDescriptor.h>

#include <core/json/JsonParser.h>
#include <core/metadata/DataSchemaFields.h>

#include <SDL3/SDL.h>

#include <algorithm>
#include <utility>

namespace
{
    DataSchema MakeLaunchDescriptorSchema()
    {
        DataSchema schema;
        schema.TypeName = "launch";
        schema.DisplayName = "Launch descriptor";
        schema.Root = DataField::Record({}, "Launch descriptor", "What a game process runs.", {
            DataField::Record("app", "Application", "What the game is, in place of what it says itself.", {
                DataField::Field("id", DataFieldKind::String, "Id", "Names the folder its settings, saves and logs go in."),
                DataField::Field("name", DataFieldKind::String, "Name", "What a player sees."),
                DataField::Field("version", DataFieldKind::String, "Version", "The game's own.", false),
                DataField::Field("build", DataFieldKind::String, "Build", "Which build of that version.", false),
            }, false),
            DataField::Field("module", DataFieldKind::String, "Module", "The game's library."),
            DataField::ArrayOf("content", "Content", "What is mounted, in order.",
                               DataField::Field({}, DataFieldKind::String, "Root", "A folder or a package."), true),
            DataField::Field("mods", DataFieldKind::Bool, "Mods", "Whether it takes mods.", false),
        });
        return schema;
    }

    const DataSchema& LaunchDescriptorSchema()
    {
        static const DataSchema schema = MakeLaunchDescriptorSchema();
        return schema;
    }

    // The first field that is there and empty, or null.
    const char* EmptyField(const JsonValue& json)
    {
        if (json.Find("module")->AsString().empty())
            return "module";
        if (const JsonValue* app = json.Find("app"))
            for (const char* key : { "id", "name" })
                if (app->Find(key)->AsString().empty())
                    return key;
        const auto& content = json.Find("content")->AsArray();
        const bool namesNothing =
            std::ranges::any_of(content, [](const JsonValue& root) { return root.AsString().empty(); });
        return namesNothing ? "content" : nullptr;
    }
}

std::optional<LaunchDescriptor> ParseLaunchDescriptor(const JsonValue& json, const std::filesystem::path& folder,
                                                      std::string& error)
{
    std::vector<DataValidationError> wrong;
    if (!ValidateDataAgainstSchema(json, LaunchDescriptorSchema(), wrong))
    {
        error = FormatDataValidationErrors(wrong);
        return std::nullopt;
    }
    if (const char* empty = EmptyField(json))
    {
        error = std::string("'") + empty + "' is empty";
        return std::nullopt;
    }

    LaunchDescriptor launch;
    if (const JsonValue* app = json.Find("app"))
    {
        AppConfigError identity;
        launch.App = DeserializeAppConfig(*app, &identity);
        if (!launch.App.has_value())
        {
            error = std::move(identity.Message);
            return std::nullopt;
        }
    }
    const auto fromFolder = [&folder](const JsonValue& path) { return (folder / path.AsString()).lexically_normal(); };
    launch.Module = fromFolder(*json.Find("module"));
    for (const JsonValue& root : json.Find("content")->AsArray())
        launch.ContentRoots.push_back(fromFolder(root).string());
    const JsonValue* mods = json.Find("mods");
    launch.Mods = mods != nullptr && mods->AsBool();
    return launch;
}

std::optional<LaunchDescriptor> ReadLaunchDescriptor(const std::filesystem::path& file, std::string& error)
{
    const std::optional<JsonValue> json = JsonParseFile(file, &error);
    if (!json.has_value())
        return std::nullopt;
    std::optional<LaunchDescriptor> launch =
        ParseLaunchDescriptor(*json, std::filesystem::absolute(file).parent_path(), error);
    if (!launch.has_value())
        error.insert(0, "'" + file.string() + "': ");
    return launch;
}

std::filesystem::path LaunchDescriptorFile()
{
    const char* folder = SDL_GetBasePath();
    return folder != nullptr ? std::filesystem::path(folder) / "launch.json" : std::filesystem::path{};
}
