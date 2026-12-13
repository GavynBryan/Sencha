#pragma once

#include <filesystem>
#include <string_view>

class Logger;
struct RuntimeAssets;

// Mounting a content root into an asset stack: what a runtime host, the scene
// viewer, and the editor each did by hand with the same four calls in the same
// order.
//
// A content root is an authored directory with a `.cooked` sibling holding the
// cook cache. Mounting it is two steps because the editor needs to work between
// them: it imports source assets on demand after the scan has classified them
// and before the cooked overlay is registered, so a dropped .png or .blend is
// cooked and then resolves through the cooked index like any other artifact.
//
// These functions fill an AssetRegistry, and MountCookedFile also replaces what
// the stack holds of a file a cook rewrote. They do not compose the stack,
// publish a world resource, or decide which roots exist -- the caller owns all
// three.
struct ContentRootPaths
{
    // The authored directory, as given.
    std::filesystem::path Authored;
    // Its cook cache, `Authored/.cooked`. Scanned for the artifacts whose
    // location keys them; the index inside it is read by RegisterCookedContent.
    std::filesystem::path Cooked;
};

[[nodiscard]] ContentRootPaths ResolveContentRoot(const std::filesystem::path& root);

// Registers every file under the root and its cook cache whose extension a
// registered kind claims. Cooked artifacts scanned here win over authored ones
// by being registered second.
void ScanContentRoot(const ContentRootPaths& root, RuntimeAssets& assets);

// Registers the cooked index: artifacts the physical scan cannot key, notably a
// cooked texture still serving its source virtual path, and the id every
// artifact goes by.
void RegisterCookedContent(const ContentRootPaths& root, RuntimeAssets& assets);

// Both steps in order, for a caller with nothing to do between them.
void MountContentRoot(const ContentRootPaths& root, RuntimeAssets& assets);

// A file a cook wrote into the root's cook cache, as the stack reads it from now
// on: registered by its location when it is new, and replaced in place where the
// stack holds it already.
void MountCookedFile(const ContentRootPaths& root, RuntimeAssets& assets, const std::filesystem::path& file);

// A scene a cook published, with every dependency it names that the cook wrote
// into the cache -- the cell meshes and atlases a new cook adds -- each mounted
// as MountCookedFile mounts one file, the scene last so it reads them as they
// are now. What it names outside the cache is authored and was mounted with
// the root. Collision blobs are read from disk by path and need no mount.
void MountCookedScene(const ContentRootPaths& root, RuntimeAssets& assets, const std::filesystem::path& scene);
