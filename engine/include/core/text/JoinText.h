#pragma once

#include <span>
#include <string>
#include <string_view>

[[nodiscard]] std::string JoinText(std::span<const std::string> parts, std::string_view separator);
