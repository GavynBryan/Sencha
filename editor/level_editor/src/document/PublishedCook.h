#pragma once

#include <assets/runtime/ContentMount.h>
#include <zone/ZoneId.h>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

class EditorDocument;
struct DocumentCookResult;

// How a standalone cook of a document is named, where a published cook is found
// again on disk -- what the compiled view shows, including a cook from an
// earlier editor session -- and how the running editor takes one up.

// A standalone cook takes the level's file name, "untitled" before a save.
[[nodiscard]] std::string StandaloneCookName(const EditorDocument& document);

// The project-relative source a cook of the document reads, by itself or in a world: the document's real
// location, so prefabs/door.sscene publishes under prefabs/ and levels under
// levels/; an unsaved document falls back to the levels/ convention.
[[nodiscard]] std::string DocumentCookSource(const EditorDocument& document, std::string_view levelName);

// The .smap a standalone cook of `document` publishes; empty for a document
// never saved.
[[nodiscard]] std::filesystem::path StandaloneCookScenePath(const std::filesystem::path& assetsRoot,
                                                            const EditorDocument& document);

// The .smap the last cook of the world `worldStem` published for `zone`, or for
// the world scene without one, as its cooked world manifest names it; empty
// when that cook is absent.
[[nodiscard]] std::filesystem::path WorldCookScenePath(const std::filesystem::path& assetsRoot,
                                                       std::string_view worldStem, std::optional<ZoneId> zone);

// A scene a cook published, with every dependency and sidecar it names that the
// cook wrote into the cache -- the cell meshes and atlases a new cook adds --
// each mounted as MountCookedFile mounts one file, the scene last so it reads
// them as they are now. What it names outside the cache is authored and was
// mounted with the root.
void MountCookedScene(const ContentRootPaths& root, RuntimeAssets& assets, const std::filesystem::path& scene);

// MountCookedScene for a document cooked by itself: its scene goes by the id the
// document states, as it will once the root is mounted again, and what the cook
// withdrew is unregistered.
void MountStandaloneCook(const ContentRootPaths& root, RuntimeAssets& assets, const DocumentCookResult& cook);
