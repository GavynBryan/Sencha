#pragma once

#include "map/BoxMap.h"

#include <core/metadata/DataSchema.h>

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// What is written on a box of a document's map, in lines a box of its width is sure to have room for.

[[nodiscard]] std::vector<std::string> WrapForBox(const MapBox& box, std::string_view text, std::size_t mostLines);
// The first line is its title.
void TitleBox(MapBox& box, std::string_view text, std::size_t mostLines);
// The box takes `tone` unless it has failed already.
void NoteProblem(MapBox& box, std::string_view problem, MapTone tone);
// What is said about the element at `path` itself.
void NoteSaidAt(MapBox& box, std::string_view path, std::span<const DataValidationError> said, MapTone tone);
// How much is wrong further inside it.
void NoteProblemsWithin(MapBox& box, std::string_view path, std::span<const DataValidationError> problems);
// Keeps `most` notes, the last of which says how many were left out.
void CutNotes(MapBox& box, std::size_t most);
