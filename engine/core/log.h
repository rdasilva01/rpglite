#pragma once

#if defined(__GNUC__) || defined(__clang__)
#define RPGLITE_PRINTF(fmt_index, args_index) __attribute__((format(printf, fmt_index, args_index)))
#else
#define RPGLITE_PRINTF(fmt_index, args_index)
#endif

namespace engine {

// printf-style logging. One line per call; a newline is appended.
void logInfo(const char* fmt, ...) RPGLITE_PRINTF(1, 2);
void logError(const char* fmt, ...) RPGLITE_PRINTF(1, 2);

}  // namespace engine
