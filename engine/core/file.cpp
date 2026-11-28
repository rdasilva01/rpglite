#include "engine/core/file.h"

#include <fstream>
#include <sstream>

#include "engine/core/log.h"

namespace engine {

std::optional<std::string> readTextFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        logError("cannot open %s", path.c_str());
        return std::nullopt;
    }
    std::ostringstream contents;
    contents << in.rdbuf();
    return contents.str();
}

}  // namespace engine
