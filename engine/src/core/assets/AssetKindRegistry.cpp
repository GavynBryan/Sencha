#include <core/assets/AssetKindRegistry.h>

#include <algorithm>
#include <utility>

bool AssetKindRegistry::Register(AssetKindRegistration registration)
{
    if (registration.Type == AssetType::Unknown || registration.Name.empty()
        || Find(registration.Type) != nullptr)
    {
        return false;
    }

    // A half-wired kind would fail later, at a commit or a lease, far from the
    // registration that caused it.
    if ((registration.Store != nullptr) != (registration.Commit != nullptr))
        return false;

    if (registration.Store != nullptr && registration.Store->Type() != registration.Type)
        return false;

    if (registration.ListStore != nullptr
        && (registration.Store == nullptr || registration.ListStore->Type() != registration.Type))
    {
        return false;
    }

    if (registration.Reload != nullptr && !registration.IsLoadable())
        return false;

    if (registration.StandIn != nullptr && registration.Reload == nullptr)
        return false;

    for (const std::string& extension : registration.RuntimeExtensions)
    {
        if (extension.empty() || FindTypeByExtension(extension) != AssetType::Unknown)
            return false;
    }

    Registrations.push_back(std::move(registration));
    return true;
}

const AssetKindRegistration* AssetKindRegistry::Find(AssetType type) const
{
    const auto it = std::find_if(Registrations.begin(), Registrations.end(),
        [type](const AssetKindRegistration& registration)
        {
            return registration.Type == type;
        });
    return it == Registrations.end() ? nullptr : &*it;
}

AssetKindRegistration* AssetKindRegistry::Find(AssetType type)
{
    const auto it = std::find_if(Registrations.begin(), Registrations.end(),
        [type](const AssetKindRegistration& registration)
        {
            return registration.Type == type;
        });
    return it == Registrations.end() ? nullptr : &*it;
}

AssetType AssetKindRegistry::FindTypeByExtension(std::string_view extension) const
{
    for (const AssetKindRegistration& registration : Registrations)
    {
        const auto it = std::find(registration.RuntimeExtensions.begin(),
                                  registration.RuntimeExtensions.end(),
                                  extension);
        if (it != registration.RuntimeExtensions.end())
            return registration.Type;
    }
    return AssetType::Unknown;
}

std::span<const AssetKindRegistration> AssetKindRegistry::Entries() const
{
    return Registrations;
}

AssetKindRegistration MakeBuiltinAssetKind(AssetType type)
{
    const AssetKindRegistration* kind = BuiltinAssetKindRegistry().Find(type);
    return kind != nullptr ? *kind : AssetKindRegistration{};
}

const AssetKindRegistry& BuiltinAssetKindRegistry()
{
    static const AssetKindRegistry kinds = []
    {
        AssetKindRegistry built;
        const auto add = [&built](AssetType type, std::string name, std::vector<std::string> extensions)
        {
            AssetKindRegistration kind;
            kind.Type = type;
            kind.Name = std::move(name);
            kind.RuntimeExtensions = std::move(extensions);
            (void)built.Register(std::move(kind));
        };
        // Source formats (.png, .gltf, ...) are deliberately absent: they reach the
        // registry through import-on-demand, registered under their virtual path
        // against the cooked artifact (docs/assets/pipeline.md, Decision B).
        add(AssetType::StaticMesh, "StaticMesh", { ".smesh" });
        add(AssetType::SkinnedMesh, "SkinnedMesh", { ".skmesh" });
        add(AssetType::Material, "Material", { ".smat" });
        add(AssetType::Texture, "Texture", { ".stex" });
        add(AssetType::Scene, "Scene", { ".smap" });
        add(AssetType::Audio, "Audio", { ".sclip", ".soggclip" });
        add(AssetType::CompressedAudio, "CompressedAudio", { ".sogg" });
        add(AssetType::Skeleton, "Skeleton", { ".sskel" });
        add(AssetType::AnimationClip, "AnimationClip", { ".sanim" });
        add(AssetType::Data, "Data", { ".sdata" });
        // Fonts before packages: a package's staging declares the faces it needs
        // as dependencies, and registration order is what the preloader walks.
        add(AssetType::Font, "Font", { ".sfont" });
        add(AssetType::UiPackage, "UiPackage", { ".sui" });
        // Zone sidecars: read by the zone that names them, never held resident as assets.
        add(AssetType::Collision, "Collision", { ".scol" });
        add(AssetType::ProbeVolume, "ProbeVolume", { ".sprobe" });
        add(AssetType::Navigation, "Navigation", { ".snav" });
        add(AssetType::Acoustics, "Acoustics", { ".sacoustic" });
        // Read once by LoadedLevel, which keeps the world it describes.
        add(AssetType::World, "World", { ".swmap" });
        return built;
    }();
    return kinds;
}
