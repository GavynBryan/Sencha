#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

// Words broken into lines before they are drawn. Lengths are in widths of a lowercase letter,
// and never less than the editor's font takes.

[[nodiscard]] float LettersAcross(std::string_view text);

// Between words, or inside one that is longer than a line. What is over `most` lines is left out,
// and the last then ends in an ellipsis.
[[nodiscard]] std::vector<std::string> WrapWords(std::string_view text, float length, std::size_t most);
