#include "engine/core/log.h"

#include <cstdarg>
#include <cstdio>

namespace engine {
namespace {

void writeLine(std::FILE* out, const char* tag, const char* fmt, std::va_list args) {
    std::fprintf(out, "[%s] ", tag);
    std::vfprintf(out, fmt, args);
    std::fputc('\n', out);
    std::fflush(out);
}

}  // namespace

void logInfo(const char* fmt, ...) {
    std::va_list args;
    va_start(args, fmt);
    writeLine(stdout, "info", fmt, args);
    va_end(args);
}

void logError(const char* fmt, ...) {
    std::va_list args;
    va_start(args, fmt);
    writeLine(stderr, "error", fmt, args);
    va_end(args);
}

}  // namespace engine
