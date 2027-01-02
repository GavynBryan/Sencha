#include <core/config/AppConfig.h>

#include <core/text/Slug.h>

#include <utility>

namespace
{
    bool ReadText(const JsonValue& root, const char* key, std::string& out, std::string& error)
    {
        const JsonValue* value = root.Find(key);
        if (value == nullptr)
            return true;
        if (!value->IsString())
        {
            error = std::string("app config: '") + key + "' must be a string";
            return false;
        }
        out = value->AsString();
        return true;
    }

    bool ReadIdentity(const JsonValue& root, EngineAppConfig& out, std::string& error)
    {
        if (!root.IsObject())
        {
            error = "app config: root must be a JSON object";
            return false;
        }
        if (!ReadText(root, "id", out.Id, error) || !ReadText(root, "name", out.Name, error)
            || !ReadText(root, "version", out.Version, error) || !ReadText(root, "build", out.Build, error))
            return false;
        if (!out.Id.empty() && !IsApplicationId(out.Id))
        {
            error = "app config: 'id' names a folder, so it is lower-case letters, digits and single dashes, and '"
                + out.Id + "' is not";
            return false;
        }
        return true;
    }
}

std::string ApplicationFolderName(const EngineAppConfig& app)
{
    if (!app.Id.empty())
        return app.Id;
    std::string slug = SlugOf(app.Name);
    return slug.empty() ? "sencha-application" : slug;
}

bool IsApplicationId(std::string_view text)
{
    return !text.empty() && text == SlugOf(text);
}

std::string DescribeApplication(const EngineAppConfig& app)
{
    std::string text = app.Name;
    if (!app.Version.empty())
        text += " " + app.Version;
    if (!app.Build.empty())
        text += " (build " + app.Build + ")";
    return text;
}

std::optional<EngineAppConfig> DeserializeAppConfig(
    const JsonValue& root,
    AppConfigError* error)
{
    EngineAppConfig config;
    std::string problem;
    if (ReadIdentity(root, config, problem))
        return config;
    if (error != nullptr)
        error->Message = std::move(problem);
    return std::nullopt;
}
