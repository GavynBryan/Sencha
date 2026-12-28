#pragma once

#include <core/assets/AssetId.h>
#include <core/assets/AssetRef.h>
#include <core/identity/Id.h>
#include <core/json/JsonValue.h>
#include <ecs/ComponentTypeId.h>
#include <math/Vec.h>
#include <render/PresentationSettings.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <optional>
#include <string>
#include <vector>

class AssetRegistry;
class ComponentSerializerRegistry;
struct IComponentSerializer;

// .smap, the cooked scene container: docs/assets/pipeline.md, "The cooked scene". Derived, so a version
// bump means recook, never migrate.

inline constexpr std::uint32_t kSmapMagic = 0x50414D53; // 'SMAP' little-endian
inline constexpr std::uint32_t kSmapVersion = 6;

// Section identities, four-character codes.
inline constexpr std::uint32_t kSmapSectionStrings = 0x53525453;      // 'STRS'
inline constexpr std::uint32_t kSmapSectionDependencies = 0x53504544; // 'DEPS'
inline constexpr std::uint32_t kSmapSectionSchemas = 0x414D4353;      // 'SCMA'
inline constexpr std::uint32_t kSmapSectionEntities = 0x53544E45;     // 'ENTS'
inline constexpr std::uint32_t kSmapSectionSidecars = 0x45444953;     // 'SIDE'
// Optional: present only when the scene authors presentation settings.
inline constexpr std::uint32_t kSmapSectionPresentation = 0x53455250; // 'PRES'

// One asset this scene needs resident: the stable id when the cook knew it,
// the virtual path always (the dev-build fallback resolver). No type: what an
// asset is comes from the registry record at load time, never from a scene's
// claim about it.
struct SmapDependency
{
    AssetId Id;
    std::string Path;
};

// What the scene's brushwork collides as: a .scol, and where the collider made from it stands.
struct SmapCollision
{
    AssetRef Shape;
    Vec3d Origin{};
    // The gameplay tags its triangles name by index; tag 0 is "none". Left empty when no material has a tag.
    std::vector<std::string> Surfaces{};
};

// The files cooked beside the scene for its zone. One that is absent was never cooked.
struct SmapSidecars
{
    std::optional<SmapCollision> Collision;
    std::optional<AssetRef> Probes;
    std::optional<AssetRef> Navigation;
    std::optional<AssetRef> Acoustics;
};

struct SmapEntityRecord
{
    PersistentEntityId Persistent; // invalid for cook-generated content
    std::uint32_t Parent = UINT32_MAX; // ordinal into Entities, none by default
    std::vector<std::pair<ComponentTypeId, JsonValue>> Components;
};

// The parsed file: what a worker hands the owner-thread import.
struct SmapContents
{
    std::uint64_t ContentHash = 0;
    std::vector<SmapDependency> Dependencies;
    SmapSidecars Sidecars;
    std::vector<SmapEntityRecord> Entities;
    PresentationSettingsLayer Presentation;
    // Set by ReadSmap, never written: each field this build added to or removed from a component since the cook.
    std::vector<std::string> SchemaWarnings;
};

// Records with no parent: the roots an import of these contents produces.
[[nodiscard]] std::size_t CountRootRecords(const SmapContents& contents);

struct SmapError
{
    std::string Message;
};

// One number for how a component is stored (world/serialization/StoredComponentSchema.h), for a cook to
// notice that scenes holding it are out of date.
[[nodiscard]] std::uint64_t ComponentSchemaFingerprint(
    const IComponentSerializer& serializer);

// Parses and validates a .smap image. Worker-safe: touches no World, resolves
// no assets. A component `serializers` does not know, or a field now stored
// another way, refuses the whole file and is named.
[[nodiscard]] bool ReadSmap(std::span<const std::byte> bytes,
                            const ComponentSerializerRegistry& serializers,
                            SmapContents& out,
                            SmapError* error = nullptr);

// Reads only the dependencies and the sidecars, so it needs no serializers.
[[nodiscard]] bool ReadSmapMetadata(std::span<const std::byte> bytes,
                                    SmapContents& out,
                                    SmapError* error = nullptr);

// Every asset the scene names, its sidecars first.
[[nodiscard]] std::vector<AssetRef> AssetsNamedBy(const SmapContents& scene);

// Id-first resolution of the dependency table to the path list a preloader
// consumes: an id the registry knows yields the record's current path
// (rename-proof); anything else falls back to the cooked path. The same
// contract ResolveManifestPaths has always had.
[[nodiscard]] std::vector<std::string> ResolveSmapDependencyPaths(
    std::span<const SmapDependency> dependencies, const AssetRegistry& registry);

// The inverse of ReadSmap, kept beside it so the codec pair cannot drift.
// Component schemas are described from `serializers` at write; a component id
// with no registered serializer refuses. The scene-level cook policy that builds
// SmapContents from a cooked document lives in the cook layer.
[[nodiscard]] bool WriteSmap(const SmapContents& contents,
                             const ComponentSerializerRegistry& serializers,
                             std::vector<std::byte>& out,
                             SmapError* error = nullptr);

class EntityBuildPackage;

struct SmapPackageOptions
{
    // Drop every Identity component and the import metadata: a spawn is a
    // transient group of its own (v1).
    bool StripAuthoredIdentity = false;
};

// Converts parsed contents into detached package entities: serialized
// component payloads for owner-thread decode, persistent identity lifted as
// import metadata, parents wired by ordinal. Worker-safe, like ReadSmap.
[[nodiscard]] bool BuildEntityPackageFromSmap(
    const SmapContents& contents,
    const ComponentSerializerRegistry& serializers,
    EntityBuildPackage& package,
    SmapError* error = nullptr);

[[nodiscard]] bool BuildEntityPackageFromSmap(
    const SmapContents& contents,
    const ComponentSerializerRegistry& serializers,
    EntityBuildPackage& package,
    const SmapPackageOptions& options,
    SmapError* error = nullptr);
