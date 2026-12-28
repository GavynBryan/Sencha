#pragma once

#include <assets/runtime/ContentMount.h>
#include <zone/ZoneId.h>

#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <string_view>

class EditorDocument;
class Logger;
class LoggingProvider;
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

// The .swmap a cook of the world `worldStem` publishes.
[[nodiscard]] std::filesystem::path CookedWorldPath(const std::filesystem::path& assetsRoot,
                                                    std::string_view worldStem);

// The .smap the last cook of the world `worldStem` published for `zone`, or for
// the world scene without one; empty when that cook is absent, or cannot be
// read, which is logged.
[[nodiscard]] std::filesystem::path WorldCookScenePath(const std::filesystem::path& assetsRoot,
                                                       std::string_view worldStem, std::optional<ZoneId> zone,
                                                       LoggingProvider& logging);

// The cooked file of every scene the published world `worldStem` loads and of all they name, as weakly_canonical spells
// it. Empty when no cook has published that world: nothing is loaded by it. Absent when it or one of its scenes cannot
// be read, so nobody can say.
[[nodiscard]] std::optional<std::set<std::filesystem::path>> FilesAPublishedWorldLoads(
    const std::filesystem::path& assetsRoot, std::string_view worldStem, Logger& log);

// A scene a cook published, with every dependency and sidecar it names that the
// cook wrote into the cache -- the cell meshes and atlases a new cook adds --
// each registered, or replaced in place where the stack holds it, the scene last so
// it reads them as they are now. What it names outside the cache is authored and was
// mounted with the root.
void MountCookedScene(const std::filesystem::path& root, RuntimeAssets& assets, const std::filesystem::path& scene);

// The world a cook published, with every scene it names as MountCookedScene
// mounts one.
void MountCookedWorld(const std::filesystem::path& assetsRoot, RuntimeAssets& assets, std::string_view worldStem,
                      LoggingProvider& logging);

// MountCookedScene for a document cooked by itself: its scene goes by the id the
// document states, as it will once the root is mounted again, and what the cook
// withdrew is unregistered.
void MountStandaloneCook(const std::filesystem::path& root, RuntimeAssets& assets, const DocumentCookResult& cook);
