#pragma once

// True for a type that names another entity by its persistent identity, so an authoring surface
// offers entities for it.
template <typename T>
inline constexpr bool NamesEntity = false;
