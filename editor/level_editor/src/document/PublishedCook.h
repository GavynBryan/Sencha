#pragma once

#include <zone/ZoneId.h>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

class EditorDocument;

// How a standalone cook of a document is named, and where a published cook is
// found again on disk -- what the compiled view shows, including a cook from an
// earlier editor session.

// A standalone cook takes the level's file name, "untitled" before a save.
[[nodiscard]] std::string StandaloneCookName(const EditorDocument& document);

// The project-relative source a standalone cook reads: the document's real
// location, so prefabs/door.sscene publishes under prefabs/ and levels under
// levels/; an unsaved document falls back to the levels/ convention.
[[nodiscard]] std::string StandaloneCookSource(const EditorDocument& document, std::string_view levelName);

// The .smap a standalone cook of `document` publishes; empty for a document
// never saved.
[[nodiscard]] std::filesystem::path StandaloneCookScenePath(const std::filesystem::path& assetsRoot,
                                                            const EditorDocument& document);

// The .smap the last cook of the world `worldStem` published for `zone`, or for
// the world scene without one, as its cooked world manifest names it; empty
// when that cook is absent.
[[nodiscard]] std::filesystem::path WorldCookScenePath(const std::filesystem::path& assetsRoot,
                                                       std::string_view worldStem, std::optional<ZoneId> zone);
