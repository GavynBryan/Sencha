#pragma once

#include <cstddef>
#include <set>
#include <span>
#include <stdexcept>
#include <string>

struct CoffError : std::runtime_error
{
    using std::runtime_error::runtime_error;
};

// Adds the functions an x64 COFF object defines exactly once in the program.
// Throws CoffError when the object cannot be read as one.
void CollectExportedFunctions(std::span<const std::byte> object, std::set<std::string>& names);
