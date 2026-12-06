#pragma once

#include <cstddef>
#include <cstdint>

using ComponentId = uint16_t;
constexpr ComponentId InvalidComponentId = UINT16_MAX;

constexpr size_t MaxComponents = 256;
