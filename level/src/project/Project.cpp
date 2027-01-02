#include "Project.h"

#include "json/JsonObjectEdit.h"

#include <assets/runtime/ContentRoot.h>
#include <core/assets/ContentFolder.h>
#include <core/config/AppConfig.h>
#include <core/io/FileBytes.h>
#include <core/json/JsonParser.h>
#include <core/json/JsonStringify.h>
#include <core/json/JsonValue.h>
#include <core/text/Slug.h>

#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <utility>

namespace
{
    // The inverse of ProjectDescriptor::Resolved: store a path relative to the project dir when
    // it lives under it, so a saved descriptor stays relocatable.
    std::string RelativeTo(const std::filesystem::path& dir, const std::string& absolute)
    {
        std::error_code ec;
        const std::filesystem::path rel = std::filesystem::relative(absolute, dir, ec);
        if (ec || rel.empty() || *rel.begin() == "..")
            return std::filesystem::path(absolute).generic_string();
        return rel.generic_string();
    }

    // The profiles the project defines, and the one that cooks when nobody names one.
    bool ReadCookProfileSettings(const JsonValue& project, ProjectDescriptor& out, std::string& error)
    {
        if (const JsonValue* profiles = project.Find("cookProfiles");
            profiles != nullptr && !ReadCookProfiles(*profiles, out.CookProfiles, &error))
        {
            error.insert(0, "project cook profiles: ");
            return false;
        }
        const JsonValue* named = project.Find("defaultCookProfile");
        if (named == nullptr)
            return true;
        const std::string id = named->IsString() ? named->AsString() : std::string();
        if (HasCookProfile(out.CookProfiles, id))
        {
            out.DefaultCookProfile = id;
            return true;
        }
        error = "project defaultCookProfile names no cook profile '" + id + "'";
        return false;
    }

    // What the game is: id, name and version, as launch.json states them too, and the icon.
    bool ReadIdentity(const JsonValue& project, ProjectDescriptor& out, std::string& error)
    {
        AppConfigError wrong;
        const std::optional<EngineAppConfig> app = DeserializeAppConfig(project, &wrong);
        if (!app)
        {
            error = std::move(wrong.Message);
            return false;
        }
        out.Name = project.Find("name") != nullptr ? app->Name : std::filesystem::path(out.Directory).filename().string();
        out.Id = app->Id;
        out.Version = app->Version;
        if (const JsonValue* icon = project.Find("icon"); icon != nullptr && icon->IsString())
            out.Icon = out.Resolved(icon->AsString());
        return true;
    }

    bool ReadCookAndPackageSettings(const JsonValue& project, ProjectDescriptor& out, std::string& error)
    {
        const JsonValue* groups = project.Find("packageGroups");
        return ReadCookProfileSettings(project, out, error)
            && (groups == nullptr || ReadPackageGroups(*groups, out.PackageGroups, error));
    }
}

std::string ProjectDescriptor::Resolved(std::string_view path) const
{
    return (std::filesystem::path(Directory) / path).lexically_normal().string();
}

std::vector<std::filesystem::path> ProjectDescriptor::ContentFolders() const
{
    std::vector<std::filesystem::path> folders(ContentRoots.begin(), ContentRoots.end());
    std::erase_if(folders, IsPackageFile);
    return folders;
}

std::vector<std::filesystem::path> ProjectDescriptor::ContentPackages() const
{
    std::vector<std::filesystem::path> packages(ContentRoots.begin(), ContentRoots.end());
    std::erase_if(packages, std::not_fn(IsPackageFile));
    return packages;
}

std::filesystem::path ProjectDescriptor::FirstContentFolder() const
{
    const std::vector<std::filesystem::path> folders = ContentFolders();
    return folders.empty() ? std::filesystem::path{} : folders.front();
}

bool ProjectDescriptor::Load(const std::string& path, ProjectDescriptor& out, std::string* error)
{
    const auto setError = [error](std::string message) {
        if (error != nullptr)
            *error = std::move(message);
        return false;
    };

    std::vector<std::byte> text;
    if (!ReadFileBytes(path, text))
        return setError("could not read project file '" + path + "'");

    JsonParseError parseError;
    std::optional<JsonValue> json = JsonParse(BytesAsText(text), &parseError);
    if (!json)
        return setError("project JSON parse error at " + std::to_string(parseError.Position)
                        + ": " + parseError.Message);
    if (!json->IsObject())
        return setError("project file must be a JSON object");

    const std::filesystem::path dir =
        std::filesystem::absolute(std::filesystem::path(path)).parent_path();

    out = ProjectDescriptor{};
    out.Directory = dir.lexically_normal().string();

    if (std::string wrong; !ReadIdentity(*json, out, wrong))
        return setError(std::move(wrong));

    const JsonValue* module = json->Find("gameModule");
    if (module == nullptr || !module->IsString())
        return setError("project file missing required string field 'gameModule'");
    // Empty names no module: a project of content alone.
    if (!module->AsString().empty())
        out.GameModulePath = out.Resolved(module->AsString());

    if (const JsonValue* roots = json->Find("contentRoots"); roots != nullptr && roots->IsArray())
        for (const JsonValue& entry : roots->AsArray())
            if (entry.IsString())
                out.ContentRoots.push_back(out.Resolved(entry.AsString()));

    if (std::string wrong; !ReadCookAndPackageSettings(*json, out, wrong))
        return setError(std::move(wrong));

    out.AsRead = std::move(*json);
    return true;
}

bool ProjectDescriptor::Save(const std::string& path, std::string* error)
{
    const auto setError = [error](std::string message) {
        if (error != nullptr)
            *error = std::move(message);
        return false;
    };

    const std::filesystem::path dir =
        std::filesystem::absolute(std::filesystem::path(path)).parent_path();
    Directory = dir.lexically_normal().string();

    JsonValue::Array roots;
    roots.reserve(ContentRoots.size());
    for (const std::string& root : ContentRoots)
        roots.push_back(JsonValue(RelativeTo(dir, root)));

    JsonValue root = AsRead;
    SetMember(root, "name", JsonValue(Name));
    if (!Id.empty())
        SetMember(root, "id", JsonValue(Id));
    if (!Version.empty())
        SetMember(root, "version", JsonValue(Version));
    if (!Icon.empty())
        SetMember(root, "icon", JsonValue(RelativeTo(dir, Icon)));
    SetMember(root, "gameModule", JsonValue(GameModulePath.empty() ? std::string{} : RelativeTo(dir, GameModulePath)));
    SetMember(root, "contentRoots", JsonValue(std::move(roots)));
    SetMember(root, "cookProfiles", WriteCookProfiles(CookProfiles));
    SetMember(root, "defaultCookProfile", JsonValue(DefaultCookProfile));

    if (!WriteFileText(path, JsonStringify(root, /*pretty*/ true)))
        return setError("could not write project file '" + path + "'");
    return true;
}

namespace
{
    struct NewProjectIdentity
    {
        std::string Name{};
        std::string Id{};
    };

    // The same with and without a slash at the end.
    std::string NameOfFolder(const std::filesystem::path& folder)
    {
        return std::filesystem::absolute(folder / "").parent_path().filename().string();
    }

    // Nothing, with why in `error`, when neither the name nor the folder's makes an id.
    std::optional<NewProjectIdentity> IdentifyNewProject(const std::filesystem::path& folder, const std::string& name,
                                                         std::string& error)
    {
        const std::string folderName = NameOfFolder(folder);
        NewProjectIdentity identity{ .Name = name.empty() ? folderName : name };
        identity.Id = SlugOf(identity.Name);
        if (identity.Id.empty())
            identity.Id = SlugOf(folderName);
        if (!identity.Id.empty())
            return identity;
        error = "a game's program and saves folder are named in the letters a to z and digits, and neither '"
            + identity.Name + "' nor its folder '" + folderName + "' has one; give the folder such a name";
        return std::nullopt;
    }

    // What a working copy of a template carries that a new project must not.
    bool IsLocalState(const std::filesystem::path& relative)
    {
        for (const std::filesystem::path& part : relative)
        {
            const std::string name = part.string();
            if (name == "build" || name == kCookedCacheDirName)
                return true;
        }
        const std::string file = relative.filename().string();
        return file.ends_with(".sworld.user.json");
    }
}

bool ProjectDescriptor::CreateFromTemplate(const std::string& templateDirectory,
                                           const std::string& directory,
                                           const std::string& name,
                                           ProjectDescriptor& out,
                                           std::string* error)
{
    const auto setError = [&](const std::string& message) {
        if (error) *error = message;
        return false;
    };

    const std::filesystem::path source(templateDirectory);
    const std::filesystem::path target(directory);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(source / "project.senchaproj", ec))
        return setError("'" + templateDirectory + "' is not a template: no project.senchaproj");
    if (std::filesystem::exists(target / "project.senchaproj", ec))
        return setError("'" + directory + "' already holds a project");

    std::string why;
    std::optional<NewProjectIdentity> identity = IdentifyNewProject(target, name, why);
    if (!identity)
        return setError(std::move(why));

    std::filesystem::create_directories(target, ec);
    if (ec)
        return setError("could not create '" + directory + "': " + ec.message());

    for (std::filesystem::recursive_directory_iterator it(source, ec), end; it != end;
         it.increment(ec))
    {
        const std::filesystem::path relative = std::filesystem::relative(it->path(), source, ec);
        if (IsLocalState(relative))
        {
            if (it->is_directory(ec))
                it.disable_recursion_pending();
            continue;
        }
        const std::filesystem::path destination = target / relative;
        if (it->is_directory(ec))
        {
            std::filesystem::create_directories(destination, ec);
        }
        else if (it->is_regular_file(ec))
        {
            std::filesystem::create_directories(destination.parent_path(), ec);
            std::filesystem::copy_file(it->path(), destination,
                                       std::filesystem::copy_options::overwrite_existing, ec);
        }
        if (ec)
            return setError("could not copy '" + relative.string() + "': " + ec.message());
    }
    if (ec) // what stopped the walk, which ends it as reaching the last file does
        return setError("could not read '" + templateDirectory + "': " + ec.message());

    const std::string descriptorPath = (target / "project.senchaproj").string();
    if (!Load(descriptorPath, out, error))
        return false;
    out.Name = std::move(identity->Name);
    out.Id = std::move(identity->Id);
    return out.Save(descriptorPath, error);
}

bool ProjectDescriptor::Create(const std::string& directory,
                               const std::string& name,
                               ProjectDescriptor& out,
                               std::string* error)
{
    std::string why;
    std::optional<NewProjectIdentity> identity = IdentifyNewProject(directory, name, why);
    if (!identity)
    {
        if (error != nullptr)
            *error = std::move(why);
        return false;
    }

    std::error_code ec;
    std::filesystem::create_directories(directory, ec);
    std::filesystem::create_directories(std::filesystem::path(directory) / "assets", ec);

    out = ProjectDescriptor{};
    out.Directory = std::filesystem::absolute(directory).lexically_normal().string();
    out.Name = std::move(identity->Name);
    out.Id = std::move(identity->Id);
    out.GameModulePath = out.Resolved("build/game.so");
    out.ContentRoots = { out.AssetsRoot().string() };

    const std::string descriptorPath =
        (std::filesystem::path(directory) / "project.senchaproj").string();
    return out.Save(descriptorPath, error);
}
