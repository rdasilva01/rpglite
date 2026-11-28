#pragma once

#include <optional>
#include <string>

namespace engine {

// Whole file as a string, or nullopt (after logging) if it can't be read.
std::optional<std::string> readTextFile(const std::string& path);

}  // namespace engine
